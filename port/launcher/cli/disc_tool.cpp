// eatlead-disc-tool: build the disc manifest, identify sources, install or verify from the
// command line. Prints names, sizes and hashes only, never game data.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <format>
#include <memory>
#include <string>
#include <thread>
#include <algorithm>
#include <unordered_set>

#include "core/disc_manifest.h"
#include "core/install_job.h"
#include "core/install_state.h"
#include "core/probe.h"
#include "core/game_source.h"
#include "core/shader_lists.h"
#include "miniz.h"
#include "updater/minisign.h"
#include "updater/update_manifest.h"

using namespace eatlead::launcher;

namespace {

int Usage() {
  std::fputs(
      "usage:\n"
      "  eatlead-disc-tool manifest <iso|folder> <id> <out.txt>   hash every file into a manifest\n"
      "  eatlead-disc-tool hash-report <iso|folder>               the same, to stdout, for bug reports\n"
      "  eatlead-disc-tool probe <iso|folder>                     identify against the built-in manifest\n"
      "  eatlead-disc-tool install <iso|folder> <target>          copy and verify (resumable)\n"
      "  eatlead-disc-tool verify <iso|folder>                    hash in place\n"
      "  eatlead-disc-tool check <install.toml>                   the startup check\n"
      "  eatlead-disc-tool verify-sig <key.pub> <file> <file.minisig>  check a minisign signature\n"
      "  eatlead-disc-tool make-update <staged dir> <package.zip> <version> <min_from> <channel>\n"
      "                    <notes.md> <out update.toml> [--url=https://...] [removed paths...]\n"
      "  eatlead-disc-tool audit-stage <staged dir> [--game <iso|folder>]\n"
      "                    refuse game data in a release (exit 1); with --game, also rebuild every\n"
      "                    shipped shader recipe and refuse any staged run of its microcode\n"
      "  eatlead-disc-tool shader-lists <out dir> <iso|folder> <cache file or folder>...\n"
      "                    build the shipped pipeline lists and recipes.bin from play-test caches\n"
      "  eatlead-disc-tool exe-version <eatlead.exe>     the version an exe was built as\n",
      stderr);
  return 2;
}

std::unique_ptr<GameSource> OpenSource(const fs::path& path) {
  std::error_code ec;
  if (fs::is_directory(path, ec)) {
    auto folder = FolderSource::Open(path);
    if (!folder) {
      std::fprintf(stderr, "error: %s\n", folder.error().c_str());
      return nullptr;
    }
    return std::move(*folder);
  }
  auto image = DiscImageSource::Open(path);
  if (!image) {
    std::fprintf(stderr, "error: %s\n", image.error().c_str());
    return nullptr;
  }
  return std::move(*image);
}

int BuildManifest(const fs::path& path, const std::string& id, const char* out_path) {
  auto source = OpenSource(path);
  if (!source) return 1;
  DiscManifest manifest;
  uint32_t title = 0;
  if (const SourceFile* xex = source->Find("default.xex")) {
    std::vector<uint8_t> header(static_cast<size_t>(std::min<uint64_t>(xex->size, 1 << 20)));
    if (source->Read(*xex, 0, header.data(), header.size())) {
      if (auto info = ParseXexHeader(header)) title = info->title_id;
    }
  }
  manifest.SetHeader(id, title, "Eat Lead: The Return of Matt Hazard", "default.xex");
  manifest.AddSkip("$SystemUpdate/");
  std::vector<uint8_t> buffer(4 << 20);
  uint64_t done = 0;
  for (const SourceFile& file : source->Files()) {
    if (manifest.IsSkipped(file.path)) continue;
    Xxh3Hasher hasher;
    for (uint64_t pos = 0; pos < file.size;) {
      const size_t chunk = static_cast<size_t>(std::min<uint64_t>(buffer.size(), file.size - pos));
      if (!source->Read(file, pos, buffer.data(), chunk)) {
        std::fprintf(stderr, "error: can't read %s\n", file.path.c_str());
        return 1;
      }
      hasher.Update(buffer.data(), chunk);
      pos += chunk;
    }
    manifest.AddFile({file.path, file.size, {hasher.Final()}});
    if (++done % 1000 == 0) std::fprintf(stderr, "  %llu files\n", (unsigned long long)done);
  }
  const std::string text = manifest.Serialize();
  if (!out_path) {
    std::fwrite(text.data(), 1, text.size(), stdout);
    return 0;
  }
  if (auto written = WriteFileAtomic(out_path, text); !written) {
    std::fprintf(stderr, "error: %s\n", written.error().c_str());
    return 1;
  }
  std::fprintf(stderr, "%zu files, %llu bytes, title %08X\n", manifest.Files().size(),
               (unsigned long long)manifest.TotalBytes(), title);
  return 0;
}

int Probe(const fs::path& path) {
  const ProbeResult result = ProbeSource(path, BuiltinManifest());
  std::printf("verdict %d\n%s\n%s\n", static_cast<int>(result.verdict), result.headline.c_str(),
              result.detail.c_str());
  if (result.xex) std::printf("title %08X media %08X\n", result.xex->title_id, result.xex->media_id);
  if (result.Ok()) std::printf("files %zu\n", result.source->Files().size());
  return result.Ok() ? 0 : 1;
}

int Install(const fs::path& path, const fs::path* target) {
  ProbeResult probe = ProbeSource(path, BuiltinManifest());
  if (!probe.Ok()) {
    std::fprintf(stderr, "%s\n%s\n", probe.headline.c_str(), probe.detail.c_str());
    return 1;
  }
  InstallPlan plan;
  plan.source = probe.source.get();
  plan.manifest = &BuiltinManifest();
  plan.mode = target ? InstallMode::kCopy : InstallMode::kVerify;
  if (target) plan.target = *target;
  if (auto* image = dynamic_cast<DiscImageSource*>(probe.source.get())) {
    plan.source_stamp = std::format("image:{}:{}", image->ImageSize(), image->RootStamp());
  } else {
    plan.source_stamp = "folder";
  }
  InstallJob job(plan);
  const auto start = std::chrono::steady_clock::now();
  job.Start();
  while (!job.Finished() && job.State() != JobState::kNeedsDecision) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    std::fprintf(stderr, "\r  %llu/%llu files, %.2f/%.2f GB   ",
                 (unsigned long long)job.FilesDone(), (unsigned long long)job.FilesTotal(),
                 job.BytesDone() / 1e9, job.BytesTotal() / 1e9);
  }
  const double seconds =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  const InstallReport report = job.Report();
  std::fprintf(stderr, "\nstate %d after %.1f s (%.0f MB/s)%s\n", static_cast<int>(report.state),
               seconds, job.BytesDone() / 1e6 / seconds, report.resumed ? ", resumed" : "");
  for (const auto& file : report.mismatched) std::fprintf(stderr, "  mismatch %s\n", file.c_str());
  for (const auto& file : report.missing) std::fprintf(stderr, "  missing %s\n", file.c_str());
  if (!report.error.empty()) std::fprintf(stderr, "  error: %s\n", report.error.c_str());
  return report.state == JobState::kDone ? 0 : 1;
}

int Check(const fs::path& record_path) {
  std::optional<InstallRecord> record;
  if (auto loaded = InstallRecord::Load(record_path)) {
    record = std::move(*loaded);
  } else {
    std::fprintf(stderr, "%s\n", loaded.error().c_str());
  }
  const auto start = std::chrono::steady_clock::now();
  const HealthReport health = CheckInstall(record, BuiltinManifest());
  const double ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  std::printf("health %d (%.1f ms) %s\n", static_cast<int>(health.health), ms,
              health.detail.c_str());
  return health.health == InstallHealth::kOk ? 0 : 1;
}

int VerifySignature(const fs::path& key_path, const fs::path& file, const fs::path& signature) {
  auto key_text = ReadTextFile(key_path, 1 << 16);
  auto data = ReadWholeFile(file, 1ull << 31);
  auto sig = ReadTextFile(signature, 1 << 16);
  if (!key_text || !data || !sig) {
    std::fprintf(stderr, "error: can't read the inputs\n");
    return 1;
  }
  auto key = MinisignPublicKey::Parse(*key_text);
  if (!key) {
    std::fprintf(stderr, "error: %s\n", key.error().c_str());
    return 1;
  }
  auto result = MinisignVerify(*key, *data, *sig);
  if (!result) {
    std::fprintf(stderr, "BAD: %s\n", result.error().c_str());
    return 1;
  }
  std::printf("OK, trusted comment: %s\n", result->trusted_comment.c_str());
  return 0;
}

std::expected<Sha256Digest, std::string> FileSha256(const fs::path& path, uint64_t* size) {
  auto data = ReadWholeFile(path, 1ull << 31);
  if (!data) return std::unexpected(data.error());
  *size = data->size();
  return HashSha256(*data);
}

int MakeUpdate(char** argv, int argc) {
  const fs::path staged = PathFromUtf8(argv[2]);
  const fs::path zip = PathFromUtf8(argv[3]);
  const fs::path& zip_path_for_check = zip;
  UpdateManifest manifest;
  const auto version = Version::Parse(argv[4]);
  const auto min_from = Version::Parse(argv[5]);
  if (!version || !min_from) {
    std::fprintf(stderr, "error: bad version\n");
    return 1;
  }
  manifest.version = *version;
  manifest.min_from = *min_from;
  manifest.channel = argv[6];
  manifest.released = NowUtc().substr(0, 10);
  if (auto notes = ReadTextFile(PathFromUtf8(argv[7]), 1 << 20)) manifest.notes = *notes;
  manifest.package_url = PathToUtf8(zip.filename());
  int first_removed = 9;
  if (argc > 9 && std::string_view(argv[9]).starts_with("--url=")) {
    manifest.package_url = std::string(argv[9] + 6);
    first_removed = 10;
  }
  auto package = FileSha256(zip, &manifest.package_size);
  if (!package) {
    std::fprintf(stderr, "error: %s\n", package.error().c_str());
    return 1;
  }
  manifest.package_sha256 = *package;
  std::vector<std::string> paths;
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(staged, ec); it != fs::recursive_directory_iterator(); ++it) {
    if (!it->is_regular_file()) continue;
    std::string path = PathToUtf8(it->path().lexically_relative(staged));
    std::ranges::replace(path, '\\', '/');
    if (path == "portable.txt") continue;  // Only for the portable zip.
    paths.push_back(path);
  }
  std::ranges::sort(paths);
  for (const std::string& path : paths) {
    UpdateFile file{path, 0, {}};
    auto hash = FileSha256(staged / PathFromUtf8(path), &file.size);
    if (!hash) {
      std::fprintf(stderr, "error: %s\n", hash.error().c_str());
      return 1;
    }
    file.sha256 = *hash;
    manifest.files.push_back(std::move(file));
  }
  for (int i = first_removed; i < argc; ++i) manifest.remove.emplace_back(argv[i]);
  // The package must hold every file under exactly its manifest path ('/' separators): the updater
  // matches entry names exactly. (Windows PowerShell 5.1's Compress-Archive writes '\'.)
  {
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_file(&zip, PathToUtf8(zip_path_for_check).c_str(), 0)) {
      std::fprintf(stderr, "error: the package isn't a readable zip\n");
      return 1;
    }
    std::unordered_set<std::string> names;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
      mz_zip_archive_file_stat stat;
      if (mz_zip_reader_file_stat(&zip, i, &stat) && !stat.m_is_directory) names.insert(stat.m_filename);
    }
    mz_zip_reader_end(&zip);
    int problems = 0;
    for (const std::string& name : names) {
      if (name.find('\\') != std::string::npos) {
        std::fprintf(stderr, "error: zip entry '%s' uses '\\' (must be '/')\n", name.c_str());
        ++problems;
      }
    }
    for (const UpdateFile& file : manifest.files) {
      if (!names.contains(file.path)) {
        std::fprintf(stderr, "error: '%s' is not in the package under that exact name\n", file.path.c_str());
        ++problems;
      }
    }
    if (problems) return 1;
  }
  const std::string text = manifest.Serialize();
  // Parse it back: anything the app would refuse fails the release here.
  if (auto parsed = UpdateManifest::Parse(text); !parsed) {
    std::fprintf(stderr, "error: %s\n", parsed.error().c_str());
    return 1;
  }
  if (auto written = WriteFileAtomic(PathFromUtf8(argv[8]), text); !written) {
    std::fprintf(stderr, "error: %s\n", written.error().c_str());
    return 1;
  }
  std::printf("update.toml: %zu files, package %llu bytes\n", manifest.files.size(),
               (unsigned long long)manifest.package_size);
  return 0;
}

/**
 * Release check: nothing in a staged release may be game data. Refuses any file whose XXH3-128 is
 * in the disc manifest, any XEX, any file type that only the disc has, debug symbols and map files.
 */
int ExeVersion(const fs::path& exe) {
  auto data = ReadWholeFile(exe, 1ull << 31);
  if (!data) {
    std::fprintf(stderr, "error: %s\n", data.error().c_str());
    return 1;
  }
  const std::string_view text(reinterpret_cast<const char*>(data->data()), data->size());
  // The marker is "EATLEAD_VERSION=" then a version, which starts with a digit (the bare text also
  // appears in this tool's own code).
  size_t at = text.find("EATLEAD_VERSION=");
  while (at != std::string_view::npos && !(at + 16 < text.size() && text[at + 16] >= '0' && text[at + 16] <= '9')) {
    at = text.find("EATLEAD_VERSION=", at + 1);
  }
  if (at == std::string_view::npos) {
    std::fprintf(stderr, "error: no version marker in %s\n", PathToUtf8(exe).c_str());
    return 1;
  }
  const size_t start = at + 16;
  const size_t end = text.find('\0', start);
  std::printf("%.*s\n", static_cast<int>(end - start), text.data() + start);
  return 0;
}

int ShaderLists(char** argv, int argc) {
  const fs::path out_dir = PathFromUtf8(argv[2]);
  auto game = OpenSource(PathFromUtf8(argv[3]));
  if (!game) return 1;
  std::vector<fs::path> caches;
  for (int i = 4; i < argc; ++i) {
    const fs::path path = PathFromUtf8(argv[i]);
    std::error_code ec;
    if (fs::is_directory(path, ec)) {
      for (auto it = fs::recursive_directory_iterator(path, ec); it != fs::recursive_directory_iterator(); ++it) {
        const std::string ext = ToLowerAscii(PathToUtf8(it->path().extension()));
        if (it->is_regular_file() && (ext == ".xpso" || ext == ".xsh")) caches.push_back(it->path());
      }
    } else {
      caches.push_back(path);
    }
  }
  std::sort(caches.begin(), caches.end());
  std::printf("%zu cache files\n", caches.size());
  const ShippedListsBuild build = BuildShippedLists(caches, *game);
  for (const auto& list : build.lists) {
    std::printf("%s: %zu lists (%zu of another version not used), %zu pipelines, %zu shipped\n", list.name.c_str(),
                list.files, list.older_files, list.seen, list.kept);
  }
  std::printf("shaders: %zu named, %zu in no cache, %zu not in the game files, %zu over the delta limits, "
              "%zu recipes shipped\n",
              build.shaders_needed, build.shaders_missing.size(), build.shaders_not_found.size(),
              build.shaders_over_limit.size(), build.recipes);
  for (const uint64_t hash : build.shaders_over_limit) {
    std::printf("  over the delta limits (dropped, with its pipelines): %016llx\n",
                static_cast<unsigned long long>(hash));
  }
  if (build.files.empty()) {
    std::fprintf(stderr, "error: nothing to ship\n");
    return 1;
  }
  std::error_code ec;
  fs::create_directories(out_dir, ec);
  for (const auto& [name, bytes] : build.files) {
    auto written = WriteFileAtomic(out_dir / name, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    if (!written) {
      std::fprintf(stderr, "error: %s\n", written.error().c_str());
      return 1;
    }
    std::printf("wrote %s (%zu bytes)\n", name.c_str(), bytes.size());
  }
  return 0;
}

int AuditStage(const fs::path& staged, const fs::path& game_path) {
  const DiscManifest& manifest = BuiltinManifest();
  std::unordered_set<std::string> disc_hashes;
  for (const ManifestFile& file : manifest.Files()) {
    for (const Hash128& hash : file.hashes) disc_hashes.insert(hash.Hex());
  }
  int problems = 0;
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(staged, ec); it != fs::recursive_directory_iterator(); ++it) {
    if (!it->is_regular_file()) continue;
    const std::string rel = PathToUtf8(it->path().lexically_relative(staged));
    const std::string ext = ToLowerAscii(PathToUtf8(it->path().extension()));
    for (std::string_view bad : {".pdb", ".map", ".xex", ".xexp", ".iso", ".rgn", ".gam", ".str", ".ilk", ".exp", ".lib"}) {
      if (ext == bad) {
        std::fprintf(stderr, "REFUSED %s: %s files never ship\n", rel.c_str(), ext.c_str());
        ++problems;
      }
    }
    auto data = ReadWholeFile(it->path(), 1ull << 31);
    if (!data) {
      std::fprintf(stderr, "REFUSED %s: unreadable\n", rel.c_str());
      ++problems;
      continue;
    }
    if (data->size() >= 4 && std::memcmp(data->data(), "XEX2", 4) == 0) {
      std::fprintf(stderr, "REFUSED %s: an Xbox executable\n", rel.c_str());
      ++problems;
    }
    if (!data->empty() && disc_hashes.contains(HashXxh3(*data).Hex())) {
      std::fprintf(stderr, "REFUSED %s: identical to a file from the game disc\n", rel.c_str());
      ++problems;
    }
  }
  std::unique_ptr<GameSource> game;
  if (!game_path.empty()) {
    game = OpenSource(game_path);
    if (!game) return 1;
  }
  for (const std::string& problem : AuditShippedShaders(staged, game.get())) {
    std::fprintf(stderr, "REFUSED %s\n", problem.c_str());
    ++problems;
  }
  if (problems) return 1;
  std::printf(game ? "audit-stage: OK (shader recipes rebuilt, no microcode)\n"
                   : "audit-stage: OK (no --game: the microcode scan was skipped)\n");
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) return Usage();
  const std::string command = argv[1];
  const fs::path path = PathFromUtf8(argv[2]);
  if (command == "manifest" && argc == 5) return BuildManifest(path, argv[3], argv[4]);
  if (command == "hash-report") return BuildManifest(path, "report", nullptr);
  if (command == "probe") return Probe(path);
  if (command == "install" && argc == 4) {
    const fs::path target = PathFromUtf8(argv[3]);
    return Install(path, &target);
  }
  if (command == "verify") return Install(path, nullptr);
  if (command == "check") return Check(path);
  if (command == "audit-stage" && argc == 3) return AuditStage(path, {});
  if (command == "audit-stage" && argc == 5 && std::string_view(argv[3]) == "--game") {
    return AuditStage(path, PathFromUtf8(argv[4]));
  }
  if (command == "shader-lists" && argc >= 5) return ShaderLists(argv, argc);
  if (command == "exe-version") return ExeVersion(path);
  if (command == "make-update" && argc >= 9) return MakeUpdate(argv, argc);
  if (command == "verify-sig" && argc == 5) return VerifySignature(path, PathFromUtf8(argv[3]), PathFromUtf8(argv[4]));
  return Usage();
}
