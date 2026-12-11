// eatlead updater - check, stage, swap, recover, roll back

#include "updater.h"

#include <algorithm>
#include <format>
#include <sstream>

#include "miniz.h"

#include "eatlead_toml.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <spawn.h>
extern char** environ;
#endif

namespace eatlead::launcher {

namespace {

constexpr uint64_t kMaxManifestSize = 4u << 20;
constexpr uint64_t kMaxSignatureSize = 8u << 10;
constexpr int kBootsBeforeRollbackOffer = 3;

constexpr unsigned char kReleaseKeyText[] = {
#include "release_key.inc"
};

enum class StepKind { kReplace, kAdd, kRemove };

struct Step {
  std::string path;
  StepKind kind = StepKind::kReplace;
};

struct Journal {
  std::string state;  ///< swapping, swapped, verifying, done, rolled_back
  std::string from;
  std::string to;
  int boots = 0;
  std::vector<Step> steps;
};

std::string_view KindName(StepKind kind) {
  switch (kind) {
    case StepKind::kReplace: return "replace";
    case StepKind::kAdd: return "add";
    case StepKind::kRemove: return "remove";
  }
  return "replace";
}

std::optional<Journal> LoadJournal(const UpdaterContext& context) {
  auto text = ReadTextFile(context.JournalPath(), 4 << 20);
  if (!text) return std::nullopt;
  toml::parse_result parsed = toml::parse(*text);
  if (!parsed) return std::nullopt;
  const toml::table& root = parsed.table();
  Journal journal;
  journal.state = root["state"].value_or(std::string());
  journal.from = root["from"].value_or(std::string());
  journal.to = root["to"].value_or(std::string());
  journal.boots = static_cast<int>(root["boots"].value_or(int64_t{0}));
  if (const toml::array* steps = root["step"].as_array()) {
    for (const toml::node& node : *steps) {
      const toml::table* entry = node.as_table();
      if (!entry) continue;
      Step step;
      step.path = (*entry)["path"].value_or(std::string());
      const std::string kind = (*entry)["kind"].value_or(std::string());
      step.kind = kind == "add" ? StepKind::kAdd : kind == "remove" ? StepKind::kRemove : StepKind::kReplace;
      // A journal that names a protected path is not ours to act on.
      if (!IsAllowedUpdatePath(step.path)) return std::nullopt;
      journal.steps.push_back(std::move(step));
    }
  }
  return journal;
}

std::expected<void, std::string> SaveJournal(const UpdaterContext& context, const Journal& journal) {
  toml::array steps;
  for (const Step& step : journal.steps) {
    steps.push_back(toml::table{{"path", step.path}, {"kind", std::string(KindName(step.kind))}});
  }
  toml::table root{{"state", journal.state}, {"from", journal.from}, {"to", journal.to},
                   {"boots", journal.boots}, {"step", steps}};
  std::ostringstream out;
  out << "# EatLeadRecomp updater journal. Don't edit.\n" << root << "\n";
  return WriteFileAtomic(context.JournalPath(), out.str());
}

fs::path BackupDir(const UpdaterContext& context) { return context.StateDir() / "backup"; }
fs::path StagedDir(const UpdaterContext& context, const Version& version) {
  return context.StateDir() / "staged" / version.ToString();
}
fs::path DownloadPath(const UpdaterContext& context, const Version& version) {
  return context.StateDir() / "download" / (version.ToString() + ".zip");
}

/** Moves a file aside into .update/discard; a running exe can be renamed but not deleted. */
std::expected<void, std::string> Discard(const UpdaterContext& context, const fs::path& file) {
  std::error_code ec;
  const fs::path dir = context.StateDir() / "discard";
  fs::create_directories(dir, ec);
  for (int i = 0; i < 1000; ++i) {
    const fs::path target = dir / std::format("{}-{}", i, PathToUtf8(file.filename()));
    if (fs::exists(target, ec)) continue;
    fs::rename(file, target, ec);
    if (ec) return std::unexpected(std::format("can't move '{}' aside: {}", PathToUtf8(file), ec.message()));
    return {};
  }
  return std::unexpected(std::string("too many discarded files"));
}

std::expected<void, std::string> Move(const fs::path& from, const fs::path& to) {
  std::error_code ec;
  fs::create_directories(to.parent_path(), ec);
  fs::rename(from, to, ec);
  if (ec) {
    return std::unexpected(std::format("can't move '{}' to '{}': {}", PathToUtf8(from), PathToUtf8(to),
                                       ec.message()));
  }
  return {};
}

/** Reverses recorded steps, newest first. Keeps going past errors and reports the first. */
/**
 * Reverses recorded steps, newest first, from whatever state a power cut left them in. Steps are
 * journaled before their moves (write-ahead), so a step may be recorded but only half done:
 *   replace: nothing moved / target moved to backup / staged file also moved in.
 *   add:     nothing moved / staged file moved in.
 *   remove:  nothing moved / target moved to backup.
 * The backup is the old file: if it exists it goes back over whatever is at the target; if it
 * doesn't, the old file never left. Each step can run any number of times. Keeps going past errors
 * and reports the first.
 */
std::expected<void, std::string> Undo(const UpdaterContext& context, const std::vector<Step>& steps) {
  std::expected<void, std::string> first_error;
  std::error_code ec;
  for (auto it = steps.rbegin(); it != steps.rend(); ++it) {
    const fs::path target = context.program_dir / PathFromUtf8(it->path);
    const fs::path backup = BackupDir(context) / PathFromUtf8(it->path);
    std::expected<void, std::string> result;
    switch (it->kind) {
      case StepKind::kReplace:
      case StepKind::kRemove:
        if (fs::exists(backup, ec)) {
          if (fs::exists(target, ec)) result = Discard(context, target);
          if (result) result = Move(backup, target);
        }
        break;
      case StepKind::kAdd:
        if (fs::exists(target, ec)) result = Discard(context, target);
        break;
    }
    if (!result && first_error) first_error = result;
  }
  return first_error;
}

std::expected<Sha256Digest, std::string> HashFileSha256(const fs::path& path, uint64_t* size) {
  FileReader reader;
  if (auto opened = reader.Open(path); !opened) return std::unexpected(opened.error());
  Sha256 sha;
  std::vector<uint8_t> buffer(1 << 20);
  for (uint64_t pos = 0; pos < reader.Size();) {
    const size_t chunk = static_cast<size_t>(std::min<uint64_t>(buffer.size(), reader.Size() - pos));
    if (!reader.ReadAt(pos, buffer.data(), chunk)) return std::unexpected(std::string("read error"));
    sha.Update(buffer.data(), chunk);
    pos += chunk;
  }
  if (size) *size = reader.Size();
  return sha.Final();
}

void RemoveQuietly(const fs::path& path) {
  std::error_code ec;
  fs::remove_all(path, ec);
}

}  // namespace

const MinisignPublicKey& ReleaseKey() {
  static const MinisignPublicKey key = [] {
    const std::string_view text(reinterpret_cast<const char*>(kReleaseKeyText), sizeof(kReleaseKeyText));
    auto parsed = MinisignPublicKey::Parse(text);
    return parsed ? *parsed : MinisignPublicKey{};  // All zero: no signature can match.
  }();
  return key;
}

CheckResult CheckForUpdate(const UpdaterContext& context, const std::string& feed_url,
                           bool allow_prerelease) {
  CheckResult result;
  result.base_url = feed_url;
  const auto fail = [&](std::string error) {
    result.status = CheckStatus::kError;
    result.error = std::move(error);
    return result;
  };
  if (context.managed_elsewhere) return fail("Recomp Launcher updates this copy");
  if (context.key.key == std::array<uint8_t, 32>{}) return fail("this build has no release key");
  // Without a real version, "newer" means nothing: an old signed release could be replayed.
  if (context.current == Version{}) return fail("this build has no valid version number");
  auto manifest_text = context.transport->Fetch(ResolveUrl(feed_url, "update.toml"), kMaxManifestSize);
  if (!manifest_text) return fail(manifest_text.error());
  auto signature = context.transport->Fetch(ResolveUrl(feed_url, "update.toml.minisig"), kMaxSignatureSize);
  if (!signature) return fail(signature.error());
  // The signature is checked before the manifest is even parsed.
  auto verified = MinisignVerify(
      context.key,
      std::span(reinterpret_cast<const uint8_t*>(manifest_text->data()), manifest_text->size()),
      *signature);
  if (!verified) return fail(verified.error());
  auto manifest = UpdateManifest::Parse(*manifest_text);
  if (!manifest) return fail(manifest.error());
  if (manifest->version <= context.current ||
      (manifest->version.IsPrerelease() && !allow_prerelease)) {
    result.status = CheckStatus::kUpToDate;
  } else if (context.current < manifest->min_from) {
    result.status = CheckStatus::kTooOld;
  } else {
    result.status = CheckStatus::kAvailable;
  }
  result.manifest = std::move(*manifest);
  return result;
}

std::expected<void, std::string> DownloadAndStage(const UpdaterContext& context, const CheckResult& check,
                                                  const std::function<bool(uint64_t, uint64_t)>& progress) {
  if (context.managed_elsewhere) return std::unexpected(std::string("Recomp Launcher updates this copy"));
  if (!check.manifest) return std::unexpected(std::string("nothing to download"));
  const UpdateManifest& manifest = *check.manifest;
  const fs::path zip_path = DownloadPath(context, manifest.version);
  fs::path part = zip_path;
  part += ".part";
  std::error_code ec;
  fs::create_directories(zip_path.parent_path(), ec);
  auto downloaded = context.transport->Download(
      ResolveUrl(check.base_url, manifest.package_url), part, manifest.package_size,
      [&](uint64_t done) { return progress ? progress(done, manifest.package_size) : true; });
  if (!downloaded) {
    fs::remove(part, ec);
    return std::unexpected("download: " + downloaded.error());
  }
  uint64_t size = 0;
  auto hash = HashFileSha256(part, &size);
  if (!hash || size != manifest.package_size || *hash != manifest.package_sha256) {
    fs::remove(part, ec);
    return std::unexpected(std::string("the downloaded package doesn't match the signed checksum"));
  }
  fs::rename(part, zip_path, ec);
  if (ec) return std::unexpected("download: " + ec.message());

  // Unpack and check every file.
  const fs::path staged = StagedDir(context, manifest.version);
  RemoveQuietly(staged);
  mz_zip_archive zip{};
  const std::string zip_utf8 = PathToUtf8(zip_path);
  if (!mz_zip_reader_init_file(&zip, zip_utf8.c_str(), 0)) {
    return std::unexpected(std::string("the package isn't a valid zip"));
  }
  struct Closer {
    mz_zip_archive* zip;
    ~Closer() { mz_zip_reader_end(zip); }
  } closer{&zip};
  std::vector<bool> seen(manifest.files.size(), false);
  const mz_uint count = mz_zip_reader_get_num_files(&zip);
  for (mz_uint i = 0; i < count; ++i) {
    mz_zip_archive_file_stat stat;
    if (!mz_zip_reader_file_stat(&zip, i, &stat)) return std::unexpected(std::string("damaged zip"));
    if (stat.m_is_directory) continue;
    const std::string name = stat.m_filename;
    const auto it = std::ranges::find_if(manifest.files, [&](const UpdateFile& f) { return f.path == name; });
    if (it == manifest.files.end()) {
      // The zip is also the portable download: portable.txt and the like are not installed.
      continue;
    }
    const size_t index = static_cast<size_t>(it - manifest.files.begin());
    if (seen[index]) return std::unexpected(std::format("'{}' appears twice in the package", name));
    seen[index] = true;
    const fs::path out_path = staged / PathFromUtf8(name);
    fs::create_directories(out_path.parent_path(), ec);
    FileWriter writer;
    if (auto created = writer.Create(out_path); !created) return std::unexpected(created.error());
    struct Sink {
      FileWriter* writer;
      Sha256 sha;
      uint64_t size = 0;
      bool ok = true;
    } sink{&writer};
    const auto callback = [](void* opaque, mz_uint64, const void* data, size_t n) -> size_t {
      auto* s = static_cast<Sink*>(opaque);
      s->sha.Update(data, n);
      s->size += n;
      if (!s->writer->Write(data, n)) s->ok = false;
      return s->ok ? n : 0;
    };
    const bool extracted = mz_zip_reader_extract_to_callback(&zip, i, callback, &sink, 0);
    if (!writer.Close() || !extracted || !sink.ok) {
      return std::unexpected(std::format("can't unpack '{}'", name));
    }
    if (sink.size != it->size || sink.sha.Final() != it->sha256) {
      return std::unexpected(std::format("'{}' in the package doesn't match the signed checksum", name));
    }
#ifndef _WIN32
    // Keep the execute bit a POSIX zip records (the upper half of the external attributes).
    if (const auto mode = static_cast<unsigned>(stat.m_external_attr >> 16); mode & 0111) {
      fs::permissions(out_path, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                      fs::perm_options::add, ec);
    }
#endif
  }
  for (size_t i = 0; i < seen.size(); ++i) {
    if (!seen[i]) return std::unexpected(std::format("'{}' is missing from the package", manifest.files[i].path));
  }
  return {};
}

std::expected<void, std::string> ApplyStaged(const UpdaterContext& context,
                                             const UpdateManifest& manifest) {
  if (context.managed_elsewhere) return std::unexpected(std::string("Recomp Launcher updates this copy"));
  if (auto pending = LoadJournal(context); pending && pending->state == "swapping") {
    return std::unexpected(std::string("an earlier update is still being undone; restart first"));
  }
  const fs::path staged = StagedDir(context, manifest.version);
  std::error_code ec;
  for (const UpdateFile& file : manifest.files) {
    if (fs::file_size(staged / PathFromUtf8(file.path), ec) != file.size || ec) {
      return std::unexpected(std::format("'{}' isn't staged", file.path));
    }
  }
  // Only one previous version is kept. A backup left from before (a virus scanner holding the old
  // exe, say) would later read as "this step's old file", and recovery would restore it over a
  // good file: so the swap only starts once it is really gone.
  RemoveQuietly(BackupDir(context));
  RemoveQuietly(context.StateDir() / "discard");
  if (fs::exists(BackupDir(context), ec)) {
    return std::unexpected(std::string(
        "the previous version's backup couldn't be cleared. Close other programs (or restart the PC) "
        "and try again"));
  }

  Journal journal{"swapping", context.current.ToString(), manifest.version.ToString(), 0, {}};
  if (auto saved = SaveJournal(context, journal); !saved) return saved;

  const auto abort = [&](std::string error) -> std::expected<void, std::string> {
    auto undone = Undo(context, journal.steps);
    journal.state = "rolled_back";
    journal.steps.clear();
    (void)SaveJournal(context, journal);
    if (!undone) error += " (and undoing it failed: " + undone.error() + ")";
    return std::unexpected(error);
  };

  // Write-ahead: each step is in the synced journal before either of its moves, so a power cut
  // at any point leaves a journal that FinishPending can undo (see Undo).
  const auto record = [&](const std::string& path, StepKind kind) -> std::expected<void, std::string> {
    journal.steps.push_back({path, kind});
    return SaveJournal(context, journal);
  };
  const auto moved = [&](std::string_view what, const std::string& path) {
    if (context.after_move) context.after_move(what, path);
  };
  for (const UpdateFile& file : manifest.files) {
    const fs::path target = context.program_dir / PathFromUtf8(file.path);
    const fs::path source = staged / PathFromUtf8(file.path);
    const fs::path backup = BackupDir(context) / PathFromUtf8(file.path);
    StepKind kind = StepKind::kAdd;
    if (fs::exists(target, ec)) {
      uint64_t size = 0;
      if (auto hash = HashFileSha256(target, &size); hash && size == file.size && *hash == file.sha256) {
        continue;  // Unchanged in this release.
      }
      kind = StepKind::kReplace;
    }
    // The staged file is checked again just before it goes in, not only its size.
    uint64_t staged_size = 0;
    if (auto hash = HashFileSha256(source, &staged_size); !hash || staged_size != file.size || *hash != file.sha256) {
      return abort(std::format("'{}' changed after it was checked", file.path));
    }
    if (auto saved = record(file.path, kind); !saved) return abort(saved.error());
    if (kind == StepKind::kReplace) {
      if (auto done = Move(target, backup); !done) return abort(done.error());
      moved("backup", file.path);
    }
    if (auto done = Move(source, target); !done) return abort(done.error());
    moved("place", file.path);
  }
  for (const std::string& path : manifest.remove) {
    const fs::path target = context.program_dir / PathFromUtf8(path);
    if (!fs::exists(target, ec)) continue;
    if (auto saved = record(path, StepKind::kRemove); !saved) return abort(saved.error());
    if (auto done = Move(target, BackupDir(context) / PathFromUtf8(path)); !done) return abort(done.error());
    moved("remove", path);
  }
  journal.state = "swapped";
  if (auto saved = SaveJournal(context, journal); !saved) return abort(saved.error());
  RemoveQuietly(StagedDir(context, manifest.version));
  return {};
}

StartupReport FinishPending(const UpdaterContext& context) {
  StartupReport report;
  if (context.managed_elsewhere) return report;
  std::optional<Journal> journal = LoadJournal(context);
  if (!journal) {
    RemoveQuietly(context.StateDir() / "discard");
    return report;
  }
  report.from = journal->from;
  report.to = journal->to;
  const auto running_new = [&] {
    const auto to = Version::Parse(journal->to);
    return to && *to == context.current;
  };
  if (journal->state == "swapping") {
    auto undone = Undo(context, journal->steps);
    journal->state = "rolled_back";
    journal->steps.clear();
    (void)SaveJournal(context, *journal);
    report.state = StartupState::kRecovered;
    report.detail = undone ? "" : undone.error();
    return report;
  }
  if ((journal->state == "swapped" || journal->state == "verifying") && running_new()) {
    journal->boots += 1;
    const bool first = journal->state == "swapped";
    journal->state = "verifying";
    (void)SaveJournal(context, *journal);
    if (journal->boots >= kBootsBeforeRollbackOffer) {
      report.state = StartupState::kSuggestRollback;
    } else {
      report.state = first ? StartupState::kFinishedSwap : StartupState::kVerifying;
    }
    return report;
  }
  if (journal->state == "done" || journal->state == "rolled_back") {
    RemoveQuietly(context.StateDir() / "discard");
  }
  return report;
}

void MarkHealthy(const UpdaterContext& context, bool keep_backup) {
  if (context.managed_elsewhere) return;
  std::optional<Journal> journal = LoadJournal(context);
  if (!journal || (journal->state != "verifying" && journal->state != "swapped")) return;
  journal->state = "done";
  journal->boots = 0;
  if (!keep_backup) {
    journal->steps.clear();
    RemoveQuietly(BackupDir(context));
  }
  (void)SaveJournal(context, *journal);
  RemoveQuietly(context.StateDir() / "staged");
  RemoveQuietly(context.StateDir() / "download");
}

bool CanRollback(const UpdaterContext& context, std::string* version) {
  if (context.managed_elsewhere) return false;
  std::optional<Journal> journal = LoadJournal(context);
  if (!journal || journal->steps.empty()) return false;
  if (journal->state != "verifying" && journal->state != "done" && journal->state != "swapped") return false;
  std::error_code ec;
  for (const Step& step : journal->steps) {
    if (step.kind != StepKind::kAdd && !fs::exists(BackupDir(context) / PathFromUtf8(step.path), ec)) {
      return false;
    }
  }
  if (version) *version = journal->from;
  return true;
}

std::expected<void, std::string> Rollback(const UpdaterContext& context) {
  if (!CanRollback(context)) return std::unexpected(std::string("no previous version is kept"));
  Journal journal = *LoadJournal(context);
  auto undone = Undo(context, journal.steps);
  journal.state = "rolled_back";
  journal.steps.clear();
  (void)SaveJournal(context, journal);
  return undone;
}

std::optional<CachedCheck> LoadCachedCheck(const UpdaterContext& context) {
  if (context.managed_elsewhere) return std::nullopt;
  auto text = ReadTextFile(context.StateDir() / "check.toml", 1 << 20);
  if (!text) return std::nullopt;
  toml::parse_result parsed = toml::parse(*text);
  if (!parsed) return std::nullopt;
  const toml::table& root = parsed.table();
  CachedCheck check;
  check.checked_at = root["checked_at"].value_or(int64_t{0});
  check.available = root["available"].value_or(false);
  check.version = root["version"].value_or(std::string());
  check.notes = root["notes"].value_or(std::string());
  // Only a version newer than the running one is worth offering.
  const auto version = Version::Parse(check.version);
  if (check.available && (!version || *version <= context.current)) check.available = false;
  return check;
}

void SaveCachedCheck(const UpdaterContext& context, const CheckResult& result, int64_t now) {
  if (context.managed_elsewhere) return;
  const bool available = result.status == CheckStatus::kAvailable && result.manifest;
  toml::table root{{"checked_at", now},
                   {"available", available},
                   {"version", result.manifest ? result.manifest->version.ToString() : std::string()},
                   {"notes", result.manifest ? result.manifest->notes : std::string()},
                   {"error", result.error}};
  std::ostringstream out;
  out << root << "\n";
  (void)WriteFileAtomic(context.StateDir() / "check.toml", out.str());
}

bool CheckIsDue(const UpdaterContext& context, int hours, int64_t now) {
  if (context.managed_elsewhere) return false;
  const auto cached = LoadCachedCheck(context);
  if (!cached) return true;
  return now < cached->checked_at || now - cached->checked_at >= int64_t(hours) * 3600;
}

UpdateRun DownloadAndApply(const UpdaterContext& context, const CheckResult& check,
                           const std::atomic<bool>& cancel,
                           const std::function<void(uint64_t, uint64_t)>& progress) {
  UpdateRun run;
  auto staged = DownloadAndStage(context, check, [&](uint64_t done, uint64_t total) {
    if (progress) progress(done, total);
    return !cancel.load();
  });
  if (cancel) {
    run.outcome = UpdateOutcome::kCancelled;
    return run;
  }
  if (!staged) {
    run.error = staged.error();
    return run;
  }
  if (cancel) {  // The last moment to stop: past here the swap runs to the end.
    run.outcome = UpdateOutcome::kCancelled;
    return run;
  }
  if (auto applied = ApplyStaged(context, *check.manifest); !applied) {
    run.error = applied.error();
    return run;
  }
  run.outcome = UpdateOutcome::kApplied;
  return run;
}

bool ShouldOfferCachedUpdate(const std::optional<CachedCheck>& cached, bool checks_enabled,
                             std::string_view skipped_version) {
  return checks_enabled && cached && cached->available && cached->version != skipped_version;
}

bool RestartProgram(const fs::path& exe, const std::vector<std::string>& args) {
#ifdef _WIN32
  std::wstring command = L"\"" + exe.wstring() + L"\"";
  for (const std::string& arg : args) {
    command += L" \"";
    command += PathFromUtf8(arg).wstring();
    command += L"\"";
  }
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  const fs::path dir = exe.parent_path();
  if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(),
                      &startup, &process)) {
    return false;
  }
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return true;
#else
  std::vector<std::string> storage = {PathToUtf8(exe)};
  storage.insert(storage.end(), args.begin(), args.end());
  std::vector<char*> argv;
  for (std::string& arg : storage) argv.push_back(arg.data());
  argv.push_back(nullptr);
  pid_t pid = 0;
  return posix_spawn(&pid, storage[0].c_str(), nullptr, nullptr, argv.data(), environ) == 0;
#endif
}

}  // namespace eatlead::launcher
