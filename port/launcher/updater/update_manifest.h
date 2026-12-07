// eatlead updater - update.toml: what a release contains, signed with minisign

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include "core/hash.h"
#include "semver.h"

namespace eatlead::launcher {

struct UpdateFile {
  std::string path;  ///< Relative to the program folder, '/' separated.
  uint64_t size = 0;
  Sha256Digest sha256{};
};

/**
 * update.toml:
 *   [update]
 *   schema = 1
 *   version = "0.3.0"
 *   channel = "stable"          # or "beta"
 *   released = "2026-12-20"
 *   min_from = "0.1.0"          # oldest version that can update straight to this one
 *   notes = "..."
 *   [package]
 *   url = "EatLeadRecomp-0.3.0-win-x64.zip"   # next to update.toml, or an https GitHub URL
 *   size = 12345
 *   sha256 = "..."
 *   [[file]]
 *   path = "eatlead.exe"
 *   size = 123
 *   sha256 = "..."
 *   [remove]
 *   paths = ["old.dll"]
 */
struct UpdateManifest {
  Version version;
  std::string channel = "stable";
  std::string released;
  Version min_from;
  std::string notes;
  std::string package_url;
  uint64_t package_size = 0;
  Sha256Digest package_sha256{};
  std::vector<UpdateFile> files;
  std::vector<std::string> remove;

  /** Parses and validates: every path must pass IsAllowedUpdatePath. */
  static std::expected<UpdateManifest, std::string> Parse(std::string_view text);
  std::string Serialize() const;
};

/**
 * True for a path the updater may write: relative, '/' separated, no "..", no drive or root, and
 * not inside the game data, saves, settings, mods, caches, logs or the updater's own folder.
 */
bool IsAllowedUpdatePath(std::string_view path);

}  // namespace eatlead::launcher
