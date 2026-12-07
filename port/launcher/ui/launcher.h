// eatlead launcher - what runs before the title: the install wizard and update prompt
//
// main.cpp calls Configure from OnConfigure and hands Main to REX_TITLE_APP_MAIN. When
// --title.game_root is given (the dev setups), none of this runs and the title launches as before.

#pragma once

#include <rex/app/title_app.h>
#include <rex/cli.h>
#include <rex/result.h>
#include <rex/settings_registry.h>

namespace eatlead::launcher {

/** Registers the installer and updater settings and points the app's folders at AppData. */
rex::Result<void> Configure(rex::app::TitleApp& app, rex::SettingsRegistry& settings);

/** Init, the wizard if the game isn't installed, then LaunchTitle, Run and Shutdown. */
int Main(rex::app::TitleApp& app, const rex::CLIArgList& args);

}  // namespace eatlead::launcher
