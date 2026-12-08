// eatlead launcher - where settings, saves, caches and the game live

#pragma once

#include "file_io.h"

namespace eatlead::launcher {

inline constexpr std::string_view kAppFolderName = "EatLeadRecomp";
inline constexpr std::string_view kPortableMarker = "portable.txt";
inline constexpr std::string_view kInstallRecordName = "install.toml";

/**
 * Normal install (Windows):
 *   config_root  %APPDATA%\EatLeadRecomp         eatlead.toml, install.toml, user\ (saves), mods\
 *   local_root   %LOCALAPPDATA%\EatLeadRecomp    cache\, logs\, updates\
 * Linux: $XDG_CONFIG_HOME/EatLeadRecomp and $XDG_CACHE_HOME/EatLeadRecomp.
 * Portable (portable.txt next to the exe): both are the exe folder.
 */
struct LauncherPaths {
  fs::path exe_dir;
  bool portable = false;
  fs::path config_root;
  fs::path local_root;

  fs::path UserRoot() const { return config_root / "user"; }
  fs::path ModsRoot() const { return config_root / "mods"; }
  fs::path CacheRoot() const { return local_root / "cache"; }
  fs::path LogRoot() const { return local_root / "logs"; }
  fs::path UpdatesRoot() const { return local_root / "updates"; }
  fs::path InstallRecord() const { return config_root / kInstallRecordName; }
  /** The wizard's suggested game folder: next to the program when it can write there. */
  fs::path DefaultGameDir() const;
};

LauncherPaths ResolvePaths(const fs::path& exe_dir);

/** True when a file can be created in the folder (or its nearest existing parent). */
bool CanWriteTo(const fs::path& dir);

}  // namespace eatlead::launcher
