// eatlead launcher - removing the installed game files when the program is uninstalled

#pragma once

#include <cstdint>
#include <string>

#include "disc_manifest.h"
#include "paths.h"

namespace eatlead::launcher {

/**
 * How "eatlead.exe --delete-game-files" ended. The value is its exit code, which the uninstaller
 * (release/setup.iss) turns into a message: the player said yes to deleting the game files, so a
 * refusal or a partial delete must never pass silently.
 */
enum class DeleteOutcome : int {
  kDeleted = 0,         ///< Every file the wizard copied is gone.
  kNoRecord = 10,       ///< No install.toml (or a damaged one): nothing is known to delete.
  kNotACopy = 11,       ///< The player's own folder or disc image: never deleted.
  kNotOurInstall = 12,  ///< The folder has no marker or journal of ours: refused.
  kIncomplete = 13,     ///< Some of the game's files couldn't be deleted (in use, say).
};

struct DeleteResult {
  DeleteOutcome outcome = DeleteOutcome::kNoRecord;
  fs::path game;      ///< The install folder, when known.
  uint64_t left = 0;  ///< kIncomplete: files of ours still there.
  std::string log;    ///< One line for the log.
  int ExitCode() const { return static_cast<int>(outcome); }
};

/**
 * The uninstaller's "also delete the installed game files": deletes only what the install wizard
 * copied (the manifest's files, .partial files, the journal and marker, then folders left empty)
 * and install.toml. Only for a copy the wizard made (kind = copy, marker or journal present); a
 * folder or disc image the player pointed the wizard at is never touched, and neither is anything
 * else in the install folder (it may be a folder like D:\Games holding other games).
 * install.toml is kept when files are left, so the game still knows where they are.
 */
DeleteResult DeleteInstalledGame(const LauncherPaths& paths, const DiscManifest& manifest);

}  // namespace eatlead::launcher
