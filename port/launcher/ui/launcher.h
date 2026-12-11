// eatlead launcher - what runs before the title: the install wizard and update prompt
//
// main.cpp calls Configure from OnConfigure and hands Main to REX_TITLE_APP_MAIN. When
// --title.game_root is given (the dev setups), none of this runs and the title launches as before.

#pragma once

#include <rex/app/title_app.h>
#include <rex/cli.h>
#include <rex/result.h>
#include <rex/settings_registry.h>

#include "core/paths.h"

namespace eatlead::launcher {

/**
 * The folders in use. Dev setups keep everything next to the exe: portable.txt, or an eatlead.toml
 * already there.
 */
LauncherPaths CurrentPaths();

/** Registers the installer and updater settings and points the app's folders at AppData. */
rex::Result<void> Configure(rex::app::TitleApp& app, rex::SettingsRegistry& settings);

/**
 * Writes a problem report zip to the Desktop and returns a sentence for the player saying where it
 * is (or why it failed). For the wizard.
 */
std::string WriteProblemReportForPlayer(const LauncherPaths& paths, const std::string& note = {});

struct GameReport {
  bool saved = false;
  bool fallback = false;  ///< Saved, but not in the folder asked for (the Desktop could not take it).
  fs::path zip;
  fs::path folder;      ///< Where the zip is.
  fs::path log_folder;  ///< Where the logs are, for the player to send by hand when saving failed.
  std::string error;
};

/**
 * The in-game "Report a problem" (PC Settings): flushes this run's log, then writes the report with
 * the player's description to preferred_folder (empty: the Desktop), else the fallback folder.
 * log_folder is where this run logs (app.log_root, which --app.log_root can move), so its own log
 * goes in. Any thread; slow (it reads logs and writes a zip), so never the UI thread. Never throws.
 */
GameReport WriteProblemReportFromGame(const std::string& description, const fs::path& preferred_folder,
                                      const fs::path& log_folder);

/**
 * The save slot this copy plays (fixed before the title starts; picking another restarts the
 * program), or 0 when --app.user_root set the folder and there are no slots.
 */
int ConfiguredSaveSlot();

/** Whether the updater keeps a previous version to roll back to (none after a Setup install). */
bool PreviousVersionKept();

/** Whether Recomp Launcher started this copy (RECOMPLAUNCHER), which then does the updating. */
bool StartedByRecompLauncher();

/** Init, the wizard if the game isn't installed, then LaunchTitle, Run and Shutdown. */
int Main(rex::app::TitleApp& app, const rex::CLIArgList& args);

}  // namespace eatlead::launcher
