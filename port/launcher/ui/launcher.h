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
 * is (or why it failed). For the wizard and the in-game PC menu.
 */
std::string WriteProblemReportForPlayer(const LauncherPaths& paths, const std::string& note = {});

/**
 * The save slot this copy plays (fixed before the title starts; picking another restarts the
 * program), or 0 when --app.user_root set the folder and there are no slots.
 */
int ConfiguredSaveSlot();

/** Whether the updater keeps a previous version to roll back to (none after a Setup install). */
bool PreviousVersionKept();

/** Init, the wizard if the game isn't installed, then LaunchTitle, Run and Shutdown. */
int Main(rex::app::TitleApp& app, const rex::CLIArgList& args);

}  // namespace eatlead::launcher
