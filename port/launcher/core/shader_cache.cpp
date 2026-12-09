// eatlead launcher - shader storage preparation

#include "shader_cache.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <map>

#include "game_source.h"
#include "hash.h"
#include "shader_state.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace eatlead::launcher {

namespace {

// Mirrors the pinned SDK (third_party/rexglue-sdk at 65a50da, and eatlead/pipeline-precompile):
//   D3D12  max(PipelineDescription::kVersion 0x20210425, DXBC Modification::kVersion 0x20261127)
//          sizeof(PipelineStoredDescription) = 8 + 64
//   Vulkan max(PipelineDescription::kVersion 0x20260228, SPIR-V Modification::kVersion 13)
//          sizeof(PipelineStoredDescription) = 8 + 60 (measured: a real fbo list verifies at 68)
constexpr std::array kFormats = {
    PipelineListFormat{0x54525844, "rtv", "d3d12", 0x20261127, 72},  // 'DXRT'
    PipelineListFormat{0x4F525844, "rov", "d3d12", 0x20261127, 72},  // 'DXRO'
    PipelineListFormat{0, "fbo", "vk", 0x20260228, 68},
    PipelineListFormat{1, "fsi", "vk", 0x20260228, 68},
};
constexpr uint32_t kD3D12ShaderVersion = 0x20201219;
constexpr uint32_t kVulkanShaderVersion = 0x20261017;
constexpr uint64_t kMaxStorageFile = 256ull << 20;

uint32_t LoadLe32(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
uint32_t LoadBe32(const uint8_t* p) {
  return uint32_t(p[3]) | uint32_t(p[2]) << 8 | uint32_t(p[1]) << 16 | uint32_t(p[0]) << 24;
}
uint64_t LoadLe64(const uint8_t* p) { return uint64_t(LoadLe32(p)) | uint64_t(LoadLe32(p + 4)) << 32; }
void PutLe32(std::vector<uint8_t>& out, uint32_t v) {
  for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i)));
}
void PutBe32(std::vector<uint8_t>& out, uint32_t v) {
  for (int i = 3; i >= 0; --i) out.push_back(uint8_t(v >> (8 * i)));
}
void PutLe64(std::vector<uint8_t>& out, uint64_t v) {
  PutLe32(out, uint32_t(v));
  PutLe32(out, uint32_t(v >> 32));
}

bool Cancelled(const CancelToken* cancel) { return cancel && cancel->Cancelled(); }

std::string_view AsText(const std::vector<uint8_t>& bytes) {
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

/** Moves a file aside as <name>.old (or to `old`), replacing an older one. */
std::expected<void, std::string> SetAside(const fs::path& file, fs::path old = {}) {
  if (old.empty()) {
    old = file;
    old += kSetAsideSuffix;
  }
  std::error_code ec;
  fs::remove(old, ec);
  fs::rename(file, old, ec);
  if (ec) return std::unexpected(std::format("can't set {} aside: {}", PathToUtf8(file), ec.message()));
  return {};
}

}  // namespace

fs::path ShaderCachePaths::Prepared() const { return root / kPreparedName; }

std::optional<ShaderBackend> ShaderBackendFromDriver(std::string_view driver_name) {
  if (driver_name == "d3d12") return ShaderBackend::kD3D12;
  if (driver_name == "vulkan") return ShaderBackend::kVulkan;
  return std::nullopt;
}

std::string_view ShaderBackendName(ShaderBackend backend) {
  return backend == ShaderBackend::kD3D12 ? "d3d12" : "vulkan";
}

void CancelToken::Cancel() {
  std::lock_guard lock(mutex_);
  cancelled_ = true;
}

std::expected<void, std::string> CancelToken::Commit(
    const std::function<std::expected<void, std::string>()>& step) {
  std::lock_guard lock(mutex_);
  if (hook_) hook_();
  if (cancelled_) return std::unexpected(std::string("cancelled"));
  return step();
}

std::expected<void, std::string> CommitFile(CancelToken* cancel, const fs::path& file, std::string_view contents,
                                            const std::function<std::expected<void, std::string>()>& before,
                                            const std::function<void()>& after) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  fs::path temp = file;
  temp += ".tmp";
  {
    FileWriter writer;
    if (auto created = writer.Create(temp); !created) return created;
    if (!writer.Write(contents.data(), contents.size()) || !writer.Sync() || !writer.Close()) {
      fs::remove(temp, ec);
      return std::unexpected(std::format("can't write '{}': {}", PathToUtf8(temp), LastErrorText()));
    }
  }
  const auto step = [&]() -> std::expected<void, std::string> {
    if (before) {
      if (auto done = before(); !done) return done;
    }
    std::error_code rename_ec;
    fs::rename(temp, file, rename_ec);
    if (rename_ec) {
      return std::unexpected(std::format("can't replace '{}': {}", PathToUtf8(file), rename_ec.message()));
    }
    if (after) after();
    return {};
  };
  auto committed = cancel ? cancel->Commit(step) : step();
  if (!committed) fs::remove(temp, ec);
  return committed;
}

fs::path ShaderCachePaths::ShaderFile() const {
  return Shareable() / std::format("{:08X}.xsh", kShaderTitleId);
}

ShaderCachePaths ShaderCachePathsFor(const fs::path& exe_dir, const fs::path& cache_root) {
  return {exe_dir / "data" / "shaders", cache_root / "shaders"};
}

std::span<const PipelineListFormat> KnownListFormats() { return kFormats; }

const PipelineListFormat* FindListFormat(uint32_t magic_api) {
  for (const PipelineListFormat& format : kFormats) {
    if (format.magic_api == magic_api) return &format;
  }
  return nullptr;
}

uint32_t ShaderStorageVersion(ShaderBackend backend) {
  return backend == ShaderBackend::kD3D12 ? kD3D12ShaderVersion : kVulkanShaderVersion;
}

uint32_t PipelineStorageVersion(ShaderBackend backend) {
  return backend == ShaderBackend::kD3D12 ? kFormats[0].version : kFormats[2].version;
}

uint64_t PipelineRecord::DescriptionHash() const { return LoadLe64(bytes.data()); }
uint64_t PipelineRecord::VertexShader() const { return LoadLe64(bytes.data() + 8); }
uint64_t PipelineRecord::PixelShader() const { return LoadLe64(bytes.data() + 24); }

PipelineList ParsePipelineList(std::span<const uint8_t> bytes) {
  PipelineList list;
  if (bytes.size() < kXpsoHeaderBytes || LoadLe32(bytes.data()) != kXpsoMagic) return list;
  list.magic_api = LoadLe32(bytes.data() + 4);
  list.version = LoadBe32(bytes.data() + 8);
  list.format = FindListFormat(list.magic_api);
  if (!list.format) return list;
  list.header_ok = true;
  const size_t size = list.format->record_bytes;
  // As the SDK reads it: whole records, cut off at the first whose description hash doesn't verify.
  for (size_t at = kXpsoHeaderBytes; at + size <= bytes.size(); at += size) {
    const std::span<const uint8_t> record = bytes.subspan(at, size);
    if (HashXxh3_64(record.subspan(8)) != LoadLe64(record.data())) break;
    list.records.push_back({{record.begin(), record.end()}});
  }
  return list;
}

std::vector<uint8_t> SerializePipelineList(const PipelineList& list) {
  std::vector<uint8_t> out;
  PutLe32(out, kXpsoMagic);
  PutLe32(out, list.magic_api);
  PutBe32(out, list.version);
  for (const PipelineRecord& record : list.records) out.insert(out.end(), record.bytes.begin(), record.bytes.end());
  return out;
}

ListMergeResult MergePipelineList(std::span<const uint8_t> shipped_bytes, const fs::path& player_file,
                                  CancelToken* cancel) {
  ListMergeResult result;
  const PipelineList shipped = ParsePipelineList(shipped_bytes);
  if (!shipped.header_ok) {
    result.refused = true;
    result.error = "not a pipeline list this version knows";
    return result;
  }
  result.path = std::string(shipped.format->path);
  if (shipped.version != shipped.format->version) {
    // A release bug: the release check should have caught it. The player's file stays as it is.
    result.refused = true;
    result.error = std::format("made for pipeline storage version {:08x}, this build uses {:08x}",
                               shipped.version, shipped.format->version);
    return result;
  }
  if (shipped.records.empty() && shipped_bytes.size() > kXpsoHeaderBytes) {
    result.refused = true;
    result.error = "its records don't verify (a record size this build doesn't know)";
    return result;
  }

  std::error_code ec;
  const bool exists = fs::exists(player_file, ec);
  PipelineList player;
  bool readable = false;
  uint64_t player_size = 0;
  if (exists) {
    auto bytes = ReadWholeFile(player_file, kMaxStorageFile);
    if (!bytes) {
      result.error = bytes.error();
      return result;
    }
    player_size = bytes->size();
    player = ParsePipelineList(*bytes);
    readable = player.header_ok && player.magic_api == shipped.magic_api && player.version == shipped.version;
  }

  PipelineList merged;
  merged.magic_api = shipped.magic_api;
  merged.version = shipped.version;
  merged.format = shipped.format;
  std::set<std::vector<uint8_t>> seen;
  bool changed = !exists || !readable;
  if (readable) {
    for (PipelineRecord& record : player.records) {
      if (seen.insert(record.bytes).second) merged.records.push_back(std::move(record));
    }
    // A record cut off by a bad one (or a duplicate) is rewritten away, as the SDK would.
    changed = changed || kXpsoHeaderBytes + seen.size() * shipped.format->record_bytes != player_size;
  }
  for (const PipelineRecord& record : shipped.records) {
    if (seen.insert(record.bytes).second) {
      merged.records.push_back(record);
      ++result.added;
      changed = true;
    }
  }
  result.records = merged.records.size();
  if (changed) {
    if (Cancelled(cancel)) {
      result.error = "cancelled";
      return result;
    }
    // Another format (an older build, or the other backend): keep it as .old, never just drop it.
    // The set-aside and the rename are one commit, so a cancel can't land between them.
    const bool set_aside = exists && !readable && player_size > 0;
    const auto before = [&]() -> std::expected<void, std::string> {
      return set_aside ? SetAside(player_file) : std::expected<void, std::string>();
    };
    if (auto written = CommitFile(cancel, player_file, AsText(SerializePipelineList(merged)), before); !written) {
      result.error = written.error();
      return result;
    }
    result.set_aside = set_aside;
    result.written = true;
  }
  result.merged = std::move(merged.records);
  return result;
}

std::string RecipeDeltaProblem(const ShaderRecipe& recipe) {
  const size_t deltas = recipe.xor_deltas.size();
  if (deltas == 0) return {};
  if (recipe.type != 0) return "deltas on a pixel shader (only vertex fetch fields are patched)";
  if (deltas > kMaxRecipeDeltas) return std::format("{} deltas, more than {}", deltas, kMaxRecipeDeltas);
  if (deltas * 4 > recipe.dword_count) {
    return std::format("{} deltas over {} dwords, more than a quarter", deltas, recipe.dword_count);
  }
  for (size_t d = 0; d < deltas; ++d) {
    const auto& [dword, value] = recipe.xor_deltas[d];
    if (d > 0 && dword <= recipe.xor_deltas[d - 1].first) return "delta indices not strictly increasing";
    if (value == 0) return std::format("a zero delta at dword {}", dword);
  }
  return {};
}

std::expected<std::vector<ShaderRecipe>, std::string> ParseRecipes(std::span<const uint8_t> bytes) {
  size_t at = 0;
  auto need = [&](size_t n) { return at + n <= bytes.size(); };
  if (!need(16) || LoadLe32(bytes.data()) != kRecipesMagic) return std::unexpected("not a recipes file");
  if (LoadLe32(bytes.data() + 4) != kRecipesVersion) return std::unexpected("an unknown recipes version");
  const uint32_t path_count = LoadLe32(bytes.data() + 8);
  const uint32_t recipe_count = LoadLe32(bytes.data() + 12);
  at = 16;
  std::vector<std::string> paths;
  for (uint32_t i = 0; i < path_count; ++i) {
    if (!need(2)) return std::unexpected("truncated");
    const size_t length = bytes[at] | size_t(bytes[at + 1]) << 8;
    at += 2;
    if (!need(length)) return std::unexpected("truncated");
    paths.emplace_back(reinterpret_cast<const char*>(bytes.data() + at), length);
    at += length;
  }
  std::vector<ShaderRecipe> recipes;
  for (uint32_t i = 0; i < recipe_count; ++i) {
    if (!need(32)) return std::unexpected("truncated");
    ShaderRecipe recipe;
    recipe.ucode_hash = LoadLe64(bytes.data() + at);
    recipe.type = bytes[at + 8];
    recipe.source = static_cast<ShaderRecipe::Source>(bytes[at + 9]);
    const size_t deltas = bytes[at + 10] | size_t(bytes[at + 11]) << 8;
    recipe.dword_count = LoadLe32(bytes.data() + at + 12);
    const uint32_t path_index = LoadLe32(bytes.data() + at + 16);
    recipe.byte_offset = LoadLe64(bytes.data() + at + 20);
    // 4 reserved bytes keep the record 32 bytes long.
    at += 32;
    if (path_index >= paths.size()) return std::unexpected("a recipe names a file that isn't listed");
    recipe.path = paths[path_index];
    if (!need(deltas * 8)) return std::unexpected("truncated");
    for (size_t d = 0; d < deltas; ++d, at += 8) {
      recipe.xor_deltas.emplace_back(LoadLe32(bytes.data() + at), LoadLe32(bytes.data() + at + 4));
    }
    if (const std::string problem = RecipeDeltaProblem(recipe); !problem.empty()) {
      return std::unexpected(std::format("recipe {:016x}: {}", recipe.ucode_hash, problem));
    }
    recipes.push_back(std::move(recipe));
  }
  return recipes;
}

std::vector<uint8_t> SerializeRecipes(const std::vector<ShaderRecipe>& recipes) {
  std::vector<std::string> paths;
  std::map<std::string, uint32_t> index;
  for (const ShaderRecipe& recipe : recipes) {
    if (index.emplace(recipe.path, uint32_t(paths.size())).second) paths.push_back(recipe.path);
  }
  std::vector<uint8_t> out;
  PutLe32(out, kRecipesMagic);
  PutLe32(out, kRecipesVersion);
  PutLe32(out, uint32_t(paths.size()));
  PutLe32(out, uint32_t(recipes.size()));
  for (const std::string& path : paths) {
    out.push_back(uint8_t(path.size()));
    out.push_back(uint8_t(path.size() >> 8));
    out.insert(out.end(), path.begin(), path.end());
  }
  for (const ShaderRecipe& recipe : recipes) {
    PutLe64(out, recipe.ucode_hash);
    out.push_back(recipe.type);
    out.push_back(static_cast<uint8_t>(recipe.source));
    out.push_back(uint8_t(recipe.xor_deltas.size()));
    out.push_back(uint8_t(recipe.xor_deltas.size() >> 8));
    PutLe32(out, recipe.dword_count);
    PutLe32(out, index.at(recipe.path));
    PutLe64(out, recipe.byte_offset);
    PutLe32(out, 0);
    for (const auto& [dword, value] : recipe.xor_deltas) {
      PutLe32(out, dword);
      PutLe32(out, value);
    }
  }
  return out;
}

fs::path SetAsideShaderFile(const fs::path& xsh_file, uint32_t version) {
  fs::path old = xsh_file;
  old += std::format(".{:08x}{}", version, kSetAsideSuffix);
  return old;
}

ShaderRebuildResult RebuildShaderFile(const std::vector<ShaderRecipe>& recipes, GameSource* source,
                                      const fs::path& xsh_file, ShaderBackend backend, CancelToken* cancel,
                                      const std::function<void()>& on_shader) {
  ShaderRebuildResult result;
  const uint32_t version = ShaderStorageVersion(backend);
  std::error_code ec;
  const bool exists = fs::exists(xsh_file, ec);
  std::vector<uint8_t> out;
  PutLe32(out, kXshMagic);
  PutBe32(out, version);
  const auto is_ours = [&](const std::vector<uint8_t>& bytes) {
    return bytes.size() >= kXshHeaderBytes && LoadLe32(bytes.data()) == kXshMagic && LoadBe32(bytes.data() + 4) == version;
  };
  // Keeps a file's shaders (the SDK appends what play meets), up to the first bad one.
  const auto keep = [&](const std::vector<uint8_t>& old) {
    size_t at = kXshHeaderBytes;
    while (at + kShaderRecordHeaderBytes <= old.size()) {
      const uint64_t hash = LoadLe64(old.data() + at);
      const uint64_t ucode_bytes = uint64_t(LoadLe32(old.data() + at + 8) & 0x7FFFFFFF) * 4;
      if (at + kShaderRecordHeaderBytes + ucode_bytes > old.size()) break;
      const std::span<const uint8_t> ucode(old.data() + at + kShaderRecordHeaderBytes, ucode_bytes);
      if (HashXxh3_64(ucode) != hash) break;
      if (result.shaders.insert(hash).second) {
        out.insert(out.end(), old.data() + at, old.data() + at + kShaderRecordHeaderBytes + ucode_bytes);
      }
      at += kShaderRecordHeaderBytes + ucode_bytes;
    }
  };
  bool changed = false;  // A file with no shaders isn't worth creating: the SDK makes its own.
  fs::path set_aside_to;  // Where the current file goes, when it isn't this backend's.
  bool current_is_ours = false;
  if (exists) {
    auto bytes = ReadWholeFile(xsh_file, kMaxStorageFile);
    if (!bytes) {
      result.error = bytes.error();
      return result;
    }
    const std::vector<uint8_t>& old = *bytes;
    if (is_ours(old)) {
      current_is_ours = true;
      keep(old);
      changed = out.size() != old.size();
    } else if (!old.empty()) {
      // The other backend's file (W4), or an older build's: kept under its own version.
      const bool xsh = old.size() >= kXshHeaderBytes && LoadLe32(old.data()) == kXshMagic;
      set_aside_to = xsh ? SetAsideShaderFile(xsh_file, LoadBe32(old.data() + 4)) : fs::path();
      if (set_aside_to.empty()) {
        set_aside_to = xsh_file;
        set_aside_to += kSetAsideSuffix;
      }
      changed = true;
    }
  }
  // This backend's own file, set aside by an earlier driver switch: take its shaders back.
  const fs::path own_old = SetAsideShaderFile(xsh_file, version);
  bool restoring = false;  // Reported only once it's committed.
  if (!current_is_ours && fs::exists(own_old, ec)) {
    if (auto bytes = ReadWholeFile(own_old, kMaxStorageFile); bytes && is_ours(*bytes)) {
      keep(*bytes);
      restoring = true;
      changed = true;
    }
  }
  std::vector<uint8_t> ucode;
  for (const ShaderRecipe& recipe : recipes) {
    if (Cancelled(cancel)) {
      result.error = "cancelled";
      return result;
    }
    if (result.shaders.contains(recipe.ucode_hash)) {
      ++result.rebuilt;
    } else {
      // XEX-sourced recipes need the SDK's XEX loader, which the launcher core doesn't link (W2).
      const SourceFile* file =
          recipe.source == ShaderRecipe::Source::kDiscFile && source ? source->Find(recipe.path) : nullptr;
      const uint64_t size = uint64_t(recipe.dword_count) * 4;
      bool ok = file && recipe.dword_count > 0 && recipe.dword_count <= 0x7FFFFFFF && recipe.type <= 1 &&
                recipe.byte_offset <= file->size && size <= file->size - recipe.byte_offset;
      if (ok) {
        ucode.resize(size);
        ok = source->Read(*file, recipe.byte_offset, ucode.data(), ucode.size());
      }
      for (const auto& [dword, value] : recipe.xor_deltas) {
        if (!ok || dword >= recipe.dword_count) {
          ok = false;
          break;
        }
        uint32_t word;
        std::memcpy(&word, ucode.data() + size_t(dword) * 4, 4);
        word ^= value;
        std::memcpy(ucode.data() + size_t(dword) * 4, &word, 4);
      }
      // The hash is the only proof the bytes are the right shader.
      if (ok && HashXxh3_64(ucode) == recipe.ucode_hash) {
        PutLe64(out, recipe.ucode_hash);
        PutLe32(out, recipe.dword_count | uint32_t(recipe.type) << 31);
        out.insert(out.end(), ucode.begin(), ucode.end());
        result.shaders.insert(recipe.ucode_hash);
        ++result.rebuilt;
        changed = true;
      } else {
        ++result.dropped;
      }
    }
    if (on_shader) on_shader();
  }
  if (!changed) return result;
  if (Cancelled(cancel)) {
    result.error = "cancelled";
    return result;
  }
  // The set-aside, the rename and dropping the taken-back file are one commit.
  const auto before = [&]() -> std::expected<void, std::string> {
    return set_aside_to.empty() ? std::expected<void, std::string>() : SetAside(xsh_file, set_aside_to);
  };
  const auto after = [&] {
    std::error_code remove_ec;
    if (restoring) fs::remove(own_old, remove_ec);
  };
  if (auto written = CommitFile(cancel, xsh_file, AsText(out), before, after); !written) {
    result.error = written.error();
    return result;
  }
  result.restored = restoring;
  result.set_aside = !set_aside_to.empty();
  result.written = true;
  return result;
}

uint64_t CountUsable(const std::vector<PipelineRecord>& records, const std::set<uint64_t>& shaders) {
  return std::ranges::count_if(records, [&](const PipelineRecord& record) {
    return shaders.contains(record.VertexShader()) &&
           (record.PixelShader() == 0 || shaders.contains(record.PixelShader()));
  });
}

std::vector<fs::path> ShippedShaderFiles(const fs::path& shipped_dir) {
  std::vector<fs::path> files;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(shipped_dir, ec)) {
    if (!entry.is_regular_file(ec)) continue;
    const fs::path& path = entry.path();
    if (path.extension() == ".xpso" || path.filename() == kRecipesName) files.push_back(path);
  }
  std::ranges::sort(files, [](const fs::path& a, const fs::path& b) { return a.filename() < b.filename(); });
  return files;
}

std::string ShippedListHash(const fs::path& shipped_dir) {
  std::vector<uint8_t> all;
  for (const fs::path& file : ShippedShaderFiles(shipped_dir)) {
    const std::string name = PathToUtf8(file.filename());
    all.insert(all.end(), name.begin(), name.end());
    all.push_back(0);
    auto bytes = ReadWholeFile(file, kMaxStorageFile);
    // An unreadable file hashes differently from a readable one, so it can't look prepared.
    PutLe64(all, bytes ? bytes->size() : UINT64_MAX);
    if (bytes) all.insert(all.end(), bytes->begin(), bytes->end());
  }
  return std::format("{:016x}", HashXxh3_64(all));
}

ShaderCacheLock::~ShaderCacheLock() { Unlock(); }

bool ShaderCacheLock::TryLock(const fs::path& file) {
  if (Held()) return true;
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
#ifdef _WIN32
  HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;
  OVERLAPPED at{};
  if (!LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &at)) {
    CloseHandle(handle);
    return false;
  }
  handle_ = reinterpret_cast<intptr_t>(handle);
#else
  const int fd = open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  if (fd < 0) return false;
  if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
    close(fd);
    return false;
  }
  handle_ = fd;
#endif
  return true;
}

void ShaderCacheLock::Unlock() {
  if (!Held()) return;
#ifdef _WIN32
  CloseHandle(reinterpret_cast<HANDLE>(handle_));  // Closing the handle releases the lock.
#else
  close(static_cast<int>(handle_));
#endif
  handle_ = kNone;
}

}  // namespace eatlead::launcher
