// eatlead launcher - prepared.toml: what the shader cache was prepared from
// (notes/precompile-interface.md, "Changes from the runtime implementation" 1)
//
// <cache_root>/shaders/prepared.toml holds one [prepared] table, written only by preparation (here).
// The runtime (core/precompile_model.* on feature/precompile-runtime) reads two of its keys:
//   list_hash         a string, compared as an opaque value
//   pipelines_usable  an integer: stored pipelines the SDK can create from the prepared cache
// and keeps its own warm.toml next to it, which preparation never reads or writes.
// A missing, damaged or unknown-version file means "not prepared": preparation runs again.

#pragma once

#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "file_io.h"

namespace eatlead::launcher {

inline constexpr std::string_view kPreparedName = "prepared.toml";
inline constexpr int64_t kPreparedVersion = 1;

/** [prepared]: what the files in shaders/shareable/ were prepared from. */
struct PreparedStamp {
  std::string exe_version;
  std::string backend;           ///< The graphics driver they were prepared for: "d3d12" or "vulkan".
  uint32_t storage_version = 0;  ///< That backend's pipeline storage version.
  std::string list_hash;         ///< Of the shipped lists and recipes (ShippedListHash).
  std::string game_manifest;     ///< install.toml manifest_id: the disc the .xsh was rebuilt from.
  uint64_t shaders_rebuilt = 0;
  uint64_t shaders_dropped = 0;
  /**
   * What the runtime reads: the most usable stored pipelines in any of this backend's lists (rtv or
   * rov; fbo or fsi). The SDK picks one path at launch, and the two lists come from the same shaders,
   * so they are usable together or not at all. Rounding up is the safe side: when it errs, the
   * runtime keeps showing its screen rather than stamping a cold driver cache warm.
   */
  uint64_t pipelines_usable = 0;
  /** The same per render path ("rtv", "rov", "fbo", "fsi"), for a runtime that knows its path. */
  std::map<std::string, uint64_t> pipelines_usable_by_path;
  std::string at;

  /** Nullopt when the file is missing, damaged or of another version. */
  static std::optional<PreparedStamp> Load(const fs::path& file);
  /** The file's text; written with a temporary file and a rename by the caller. */
  std::string ToToml() const;
};

/**
 * True when the cache was prepared from exactly these inputs: the exe, the backend and its storage
 * version, the shipped lists and the disc. Counts and the time aren't inputs.
 */
bool PreparedIsCurrent(const std::optional<PreparedStamp>& prepared, const PreparedStamp& now);

}  // namespace eatlead::launcher
