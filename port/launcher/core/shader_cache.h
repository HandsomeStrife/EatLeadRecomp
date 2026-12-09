// eatlead launcher - preparing the SDK's shader storage before the title attaches
// (notes/precompile-interface.md §3, §4, §9)
//
// The SDK keeps two kinds of file in <cache_root>/shaders/shareable/:
//   445007EB.xsh                 guest shader microcode (game bytes: never shipped, rebuilt here from
//                                the player's own game files by recipe)
//   445007EB.<path>.<api>.xpso   pipeline descriptions (hashes and render state; shipped)
// Preparation merges the shipped lists into the player's and rebuilds the .xsh. Every write is a
// temporary file plus a rename, and a file whose format doesn't match is set aside as .old, never
// deleted, so the player's own discovered pipelines are never silently lost.

#pragma once

#include <atomic>
#include <cstdint>
#include <expected>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "file_io.h"

namespace eatlead::launcher {

class GameSource;

inline constexpr uint32_t kShaderTitleId = 0x445007EB;
inline constexpr std::string_view kRecipesName = "recipes.bin";
inline constexpr std::string_view kPrepareLockName = ".prepare.lock";
inline constexpr std::string_view kSetAsideSuffix = ".old";

/** Where the shipped lists are, and where the SDK keeps its storage. */
struct ShaderCachePaths {
  fs::path shipped;  ///< <program>/data/shaders: shipped lists and recipes (updater-owned).
  fs::path root;     ///< <cache_root>/shaders

  fs::path Shareable() const { return root / "shareable"; }
  /** prepared.toml (shader_state.h). The runtime's warm.toml lives next to it. */
  fs::path Prepared() const;
  fs::path Lock() const { return root / kPrepareLockName; }
  fs::path ShaderFile() const;
};

/** cache_root must be the SDK's own (REX_PATHS().cache_root), which portable mode leaves at its default. */
ShaderCachePaths ShaderCachePathsFor(const fs::path& exe_dir, const fs::path& cache_root);

/** The GPU backend whose .xsh is being prepared: both use the same file name, with different versions. */
enum class ShaderBackend { kD3D12, kVulkan };

/** From IGraphicsSystem::GetDriverName() ("d3d12", "vulkan"); nullopt for no Xenos storage at all. */
std::optional<ShaderBackend> ShaderBackendFromDriver(std::string_view driver_name);
/** The name stamped in prepared.toml: "d3d12" or "vulkan". */
std::string_view ShaderBackendName(ShaderBackend backend);

/**
 * Cancelling a job that renames files into the SDK's storage (review R2). The cancel check and the
 * rename happen under one lock, and Cancel takes the same lock: once Cancel returns, nothing more is
 * renamed into place, so a Skip can't race a last write while the title starts and opens the files.
 * The lock covers only the check and the rename (and any set-aside); the slow part, writing the
 * temporary file, happens before it.
 */
class CancelToken {
 public:
  /** Waits for a rename in progress (if any), then no further commit runs. */
  void Cancel();
  bool Cancelled() const { return cancelled_.load(); }
  /** Runs the step unless cancelled, holding the lock throughout; "cancelled" when it didn't run. */
  std::expected<void, std::string> Commit(const std::function<std::expected<void, std::string>()>& step);
  /** Runs inside the lock, before each commit's step (tests hold a commit open with it). */
  void SetCommitHookForTesting(std::function<void()> hook) { hook_ = std::move(hook); }

 private:
  std::mutex mutex_;
  std::atomic<bool> cancelled_{false};
  std::function<void()> hook_;
};

/**
 * Replaces a file atomically, unless cancelled: the contents go to <file>.tmp first (synced), then
 * `before` (a set-aside, say), the rename and `after` run as one commit of `cancel` (which may be
 * null). On any failure or a cancel, the temporary file is removed and the target is untouched.
 */
std::expected<void, std::string> CommitFile(CancelToken* cancel, const fs::path& file, std::string_view contents,
                                            const std::function<std::expected<void, std::string>()>& before = {},
                                            const std::function<void()>& after = {});

/**
 * A pipeline storage format the port knows. Until the SDK exposes them (open question W3), these
 * mirror the pinned SDK; a list whose records don't verify at this size is refused, never guessed at.
 */
struct PipelineListFormat {
  uint32_t magic_api;
  std::string_view path;  ///< "rtv", "rov", "fbo", "fsi": the render path in the file name.
  std::string_view api;   ///< "d3d12", "vk"
  uint32_t version;       ///< max(PipelineDescription::kVersion, translator Modification::kVersion)
  size_t record_bytes;    ///< sizeof(PipelineStoredDescription): u64 hash + the description.
};

inline constexpr uint32_t kXpsoMagic = 0x53504558;  // 'XEPS'
inline constexpr uint32_t kXshMagic = 0x48534558;   // 'XESH'
inline constexpr size_t kXpsoHeaderBytes = 12;      // magic, api, be_u32 version
inline constexpr size_t kXshHeaderBytes = 8;        // magic, be_u32 version
inline constexpr size_t kShaderRecordHeaderBytes = 12;  // u64 ucode hash, u32 dword_count:31 | type:1

std::span<const PipelineListFormat> KnownListFormats();
const PipelineListFormat* FindListFormat(uint32_t magic_api);
/** The .xsh header version the backend's SDK expects (ShaderStoredHeader::kVersion). */
uint32_t ShaderStorageVersion(ShaderBackend backend);
/** The D3D12 pipeline storage version, stamped into [prepared] on Windows. */
uint32_t PipelineStorageVersion(ShaderBackend backend);

/** One stored pipeline record, as raw bytes (description hash first). */
struct PipelineRecord {
  std::vector<uint8_t> bytes;
  uint64_t DescriptionHash() const;
  uint64_t VertexShader() const;
  uint64_t PixelShader() const;  ///< 0 when it draws without one.
};

struct PipelineList {
  uint32_t magic_api = 0;
  uint32_t version = 0;
  const PipelineListFormat* format = nullptr;
  std::vector<PipelineRecord> records;  ///< Only those whose description hash verifies, up to the first bad one.
  bool header_ok = false;               ///< Magic 'XEPS' and a known API.
};

PipelineList ParsePipelineList(std::span<const uint8_t> bytes);
std::vector<uint8_t> SerializePipelineList(const PipelineList& list);

/** Outcome of merging one shipped list into the player's file of the same name. */
struct ListMergeResult {
  bool refused = false;     ///< The shipped list couldn't be used; the player's file is untouched.
  bool set_aside = false;   ///< The player's file had another format and is now <name>.old.
  bool written = false;     ///< The player's file was (re)written.
  uint64_t records = 0;     ///< In the player's file afterwards.
  uint64_t added = 0;       ///< Shipped records that weren't there.
  std::string path;         ///< The render path ("rtv", ...), from the shipped header.
  std::string error;        ///< Why it was refused, or an I/O error.
  std::vector<PipelineRecord> merged;  ///< The resulting records, for counting usable pipelines.
};

/**
 * Merges a shipped list into the player's: the union, deduplicated by the full record, the
 * player's own records first. Nothing is renamed into place once cancel is set.
 */
ListMergeResult MergePipelineList(std::span<const uint8_t> shipped, const fs::path& player_file,
                                  CancelToken* cancel = nullptr);

/** How a shader is rebuilt from the player's game files (open question W1: proposed format). */
struct ShaderRecipe {
  enum class Source : uint8_t { kDiscFile = 0, kXexImage = 1 };
  uint64_t ucode_hash = 0;  ///< XXH3-64 of the rebuilt dwords, as stored (guest byte order).
  uint8_t type = 0;         ///< 0 vertex, 1 pixel (xenos::ShaderType).
  Source source = Source::kDiscFile;
  uint32_t dword_count = 0;
  std::string path;         ///< Disc path, '/' separated.
  uint64_t byte_offset = 0;
  std::vector<std::pair<uint32_t, uint32_t>> xor_deltas;  ///< (dword index, xor), vertex fetch patches.
};

/**
 * At most this many deltas per recipe, and in at most a quarter of its dwords (RecipeDeltaProblem).
 * Headroom (review RS5): the recipes shipped on 2026-12-08 reach 20 deltas and 22.2% (20 over 90
 * dwords), and 14 vertex shaders are already over 20%. A regeneration can meet a vertex shader
 * over the limit; the generator then drops it and its pipelines (counted as `shaders_over_limit`).
 */
inline constexpr size_t kMaxRecipeDeltas = 32;

/**
 * Why a recipe's deltas are more than the few vertex-fetch patches a recipe may carry; empty when
 * they're fine. Over a run of zeros each delta *is* a microcode dword, so these limits are what keep
 * microcode out of recipes.bin (review RS1): no deltas on a pixel shader, at most kMaxRecipeDeltas,
 * and at most a quarter of the shader's dwords. Each dword takes at most one delta, and a delta
 * changes it (indices strictly increasing, values non-zero, review RS4): otherwise several pairs on
 * one dword could carry any data while their XOR still rebuilds the shader. ParseRecipes refuses a
 * file with such a recipe, and the generator (FindShaderRecipes) never writes one.
 * The type is the recipe's own claim; the release audit checks it against the lists.
 */
std::string RecipeDeltaProblem(const ShaderRecipe& recipe);

inline constexpr uint32_t kRecipesMagic = 0x52534C45;  // 'ELSR'
inline constexpr uint32_t kRecipesVersion = 1;

std::expected<std::vector<ShaderRecipe>, std::string> ParseRecipes(std::span<const uint8_t> bytes);
std::vector<uint8_t> SerializeRecipes(const std::vector<ShaderRecipe>& recipes);

struct ShaderRebuildResult {
  bool set_aside = false;   ///< The old .xsh had another version and is now .xsh.<version>.old.
  bool restored = false;    ///< This backend's own .xsh, set aside by an earlier driver switch, is back.
  bool written = false;
  uint64_t rebuilt = 0;     ///< Recipes whose shader is in the file now (rebuilt or already there).
  uint64_t dropped = 0;     ///< Recipes that failed: missing file, short read, hash mismatch, XEX source.
  std::set<uint64_t> shaders;  ///< Every ucode hash in the file afterwards.
  std::string error;           ///< An I/O error: nothing was replaced.
};

/**
 * Rebuilds the recipes' shaders into the .xsh, keeping every valid shader the player's file has.
 * Each rebuilt shader is checked against its hash and dropped when it differs.
 * Both backends use the same file name with different versions (W4), so a file of the other
 * backend is set aside as <xsh>.<its version>.old, and this backend's own set-aside file, if a
 * driver switch left one, is taken back: switching drivers back and forth loses nothing.
 * `on_shader` is called after each recipe (progress).
 */
ShaderRebuildResult RebuildShaderFile(const std::vector<ShaderRecipe>& recipes, GameSource* source,
                                      const fs::path& xsh_file, ShaderBackend backend,
                                      CancelToken* cancel = nullptr,
                                      const std::function<void()>& on_shader = {});
/** Where RebuildShaderFile keeps an .xsh of another version. */
fs::path SetAsideShaderFile(const fs::path& xsh_file, uint32_t version);

/** Stored pipelines whose vertex and pixel shaders are all in `shaders`. */
uint64_t CountUsable(const std::vector<PipelineRecord>& records, const std::set<uint64_t>& shaders);

/** The shipped lists and recipes in the folder, in name order. */
std::vector<fs::path> ShippedShaderFiles(const fs::path& shipped_dir);
/** XXH3-64 (hex) over each shipped file's name, size and bytes, in name order. */
std::string ShippedListHash(const fs::path& shipped_dir);

/**
 * The shader cache lock, held by the OS (LockFileEx, flock) so a crash releases it. The game holds
 * it for its whole run: the SDK appends to the storage while playing, so another instance must not
 * prepare (and rename over) those files meanwhile.
 */
class ShaderCacheLock {
 public:
  ShaderCacheLock() = default;
  ~ShaderCacheLock();
  ShaderCacheLock(const ShaderCacheLock&) = delete;
  ShaderCacheLock& operator=(const ShaderCacheLock&) = delete;

  /** Tries once, without waiting. False when another process (or another lock object) holds it. */
  bool TryLock(const fs::path& file);
  bool Held() const { return handle_ != kNone; }
  void Unlock();

 private:
  static constexpr intptr_t kNone = -1;
  intptr_t handle_ = kNone;
};

}  // namespace eatlead::launcher
