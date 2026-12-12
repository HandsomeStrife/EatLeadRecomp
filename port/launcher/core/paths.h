// eatlead launcher - where settings, saves, caches and the game live

#pragma once

#include "file_io.h"

#include <optional>
#include <string>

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
 * Recomp Launcher (RECOMPLAUNCHER_DATA set): both are that folder, whatever portable.txt says.
 * See notes/recomp-launcher.md.
 */
struct LauncherPaths {
  fs::path exe_dir;
  bool portable = false;
  /**
   * Started by Recomp Launcher, which updates the game: our updater and shortcut edits stay off.
   * RECOMPLAUNCHER or a non-empty RECOMPLAUNCHER_DATA says so.
   */
  bool recomp_launcher = false;
  /** Both roots are the launcher's data folder (RECOMPLAUNCHER_DATA). */
  bool launcher_data = false;
  /**
   * RECOMPLAUNCHER_DATA names a folder that can't be used (relative, not a folder, missing, not
   * writable): the roots are left empty and the game must not start. Says why, for the player.
   */
  std::string data_error;
  /** A line for the log about the launcher's variables, or empty. */
  std::string data_note;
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

/** What Recomp Launcher (recomplauncher.com) tells a game it starts, read from the environment. */
struct RecompLauncherEnv {
  /** RECOMPLAUNCHER is set and isn't "0". The launcher sets "1"; anything else still means it. */
  bool present = false;
  /** RECOMPLAUNCHER_DATA as given, or nothing when it isn't set. */
  std::optional<fs::path> data;

  static RecompLauncherEnv FromProcess();
};

/**
 * The folders for a program in exe_dir. RECOMPLAUNCHER_DATA wins over portable.txt; empty, it
 * counts as not set. Relative, missing, not a folder or not writable, it sets data_error instead
 * of falling back, so this run's saves never land somewhere the player's other saves aren't.
 */
LauncherPaths ResolvePaths(const fs::path& exe_dir, const RecompLauncherEnv& launcher);
LauncherPaths ResolvePaths(const fs::path& exe_dir);

/** The exit code of a start refused for a bad RECOMPLAUNCHER_DATA (sysexits' EX_CONFIG). */
inline constexpr int kExitDataFolderRefused = 78;

/** True when a file can be created in the folder (or its nearest existing parent). */
bool CanWriteTo(const fs::path& dir);

}  // namespace eatlead::launcher
