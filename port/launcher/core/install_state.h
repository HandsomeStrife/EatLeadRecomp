// eatlead launcher - where the game is installed (install.toml), and the startup check

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "disc_manifest.h"
#include "file_io.h"

namespace eatlead::launcher {

enum class InstallKind {
  kCopy,    ///< Extracted by the wizard into its own folder (has the marker).
  kFolder,  ///< The player's extracted folder, used where it is.
  kImage,   ///< Played straight from the disc image (no copy).
};

std::string_view InstallKindName(InstallKind kind);
std::optional<InstallKind> InstallKindFromName(std::string_view name);

/** install.toml, written only by the wizard. */
struct InstallRecord {
  InstallKind kind = InstallKind::kCopy;
  fs::path game_path;  ///< Folder, or the image file for kImage.
  fs::path source;     ///< What the player picked.
  std::string manifest_id;
  uint64_t files = 0;
  uint64_t bytes = 0;
  bool override_accepted = false;  ///< "Install anyway" was chosen.
  std::vector<std::string> mismatched;
  std::vector<std::string> missing;
  uint64_t stamp_size = 0;   ///< kImage: image size; kFolder: entry size.
  int64_t stamp_time = 0;    ///< kImage: image mtime (file clock ticks).
  std::string installed_at;  ///< UTC, ISO 8601.

  static std::expected<InstallRecord, std::string> Load(const fs::path& file);
  std::expected<void, std::string> Save(const fs::path& file) const;
};

enum class InstallHealth {
  kOk,
  kNotInstalled,  ///< No install.toml.
  kGameMissing,   ///< The folder or image is gone (moved, drive unplugged).
  kIncomplete,    ///< A copy was interrupted (journal, no marker).
  kChanged,       ///< The entry executable no longer matches, or the image changed.
};

struct HealthReport {
  InstallHealth health = InstallHealth::kNotInstalled;
  std::string detail;
};

/** The fast startup check: a few milliseconds on an SSD. */
HealthReport CheckInstall(const std::optional<InstallRecord>& record, const DiscManifest& manifest);

/** Current UTC time as ISO 8601. */
std::string NowUtc();
/** Last-write time of a file as a stable integer, 0 when it can't be read. */
int64_t FileStamp(const fs::path& path);

}  // namespace eatlead::launcher
