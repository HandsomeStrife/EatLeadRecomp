// eatlead launcher - shaders.state: what the shader cache was prepared from, and what the driver
// last compiled (notes/precompile-interface.md §3.1, §6)
//
// The port alone reads and writes this file; the SDK never does. A missing or unreadable file means
// both stamps are stale, which is the harmless answer: preparation runs again and the screen shows.

#pragma once

#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "file_io.h"

namespace eatlead::launcher {

inline constexpr std::string_view kShaderStateName = "shaders.state";

/** [prepared]: what the files in shaders/shareable/ were prepared from. */
struct PreparedStamp {
  std::string exe_version;
  uint32_t storage_version = 0;  ///< The pipeline storage version the lists were checked against.
  std::string list_hash;         ///< Of the shipped lists and recipes (ShippedListHash).
  std::string game_manifest;     ///< install.toml manifest_id: the disc the .xsh was rebuilt from.
  uint64_t shaders_rebuilt = 0;
  uint64_t shaders_dropped = 0;
  /**
   * Per render path ("rtv", "rov", "fbo", "fsi"): stored pipelines whose shaders are all in the
   * prepared .xsh. The SDK leaves every other one out of pipelines_total.
   */
  std::map<std::string, uint64_t> pipelines_usable;
  std::string at;
};

/** [warm]: what the driver compiled the last time pipeline creation reached kDone. */
struct WarmStamp {
  std::string adapter;
  uint32_t vendor_id = 0;
  uint32_t device_id = 0;
  std::string driver_version;
  std::string render_path;
  std::string resolution_scale;
  uint32_t msaa = 1;
  std::string exe_version;
  std::string list_hash;
  uint64_t pipelines = 0;
  uint64_t failed = 0;
  uint64_t compile_ms = 0;
  std::string at;
};

struct ShaderState {
  std::optional<PreparedStamp> prepared;
  std::optional<WarmStamp> warm;

  /** Never fails: a missing, damaged or unknown-version file gives no stamps. */
  static ShaderState Load(const fs::path& file);
  /** Atomic (temporary file, then rename). */
  std::expected<void, std::string> Save(const fs::path& file) const;
};

/** True when the cache was prepared from exactly these inputs (exe, lists, storage, disc). */
bool PreparedIsCurrent(const std::optional<PreparedStamp>& prepared, const PreparedStamp& now);

/** Why this launch's driver compile is probably cold; kWarm when nothing changed. */
enum class ColdReason {
  kWarm,
  kFirstLaunch,
  kGameUpdated,
  kNewGraphicsCard,
  kDriverUpdated,
  kSettingsChanged,
};

/** The first mismatch in the order of §6 wins. `now` is this launch's stamp (counts unused). */
ColdReason ColdReasonFor(const std::optional<WarmStamp>& last, const WarmStamp& now);
std::string_view ColdReasonText(ColdReason reason);

/** What the SDK's precompile progress says when the overlay decides whether to stamp [warm]. */
struct PrecompileOutcome {
  bool done = false;       ///< The phase reached kDone in this process.
  uint64_t total = 0;      ///< pipelines_total
  std::string render_path; ///< The path the SDK used.
};

/**
 * Whether [warm] may be written. Only once kDone arrived (held or skipped); never when the SDK
 * created nothing although the prepared cache had usable pipelines for that path, because then the
 * SDK couldn't use its storage and nothing was compiled.
 */
bool ShouldWriteWarm(const PrecompileOutcome& outcome, const std::optional<PreparedStamp>& prepared);

/** Replaces [warm] in the file, keeping [prepared]. */
std::expected<void, std::string> SaveWarm(const fs::path& file, const WarmStamp& warm);

}  // namespace eatlead::launcher
