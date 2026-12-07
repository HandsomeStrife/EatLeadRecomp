// eatlead - "Quit Game" / "Quit to Desktop" menu items and the exit path behind them.
// See notes/menu-quit.md.

#pragma once

#include <rex/kernel/title_exit.h>
#include <rex/result.h>
#include <rex/setting.h>

namespace rex::kernel {
class TitleRuntime;
}

namespace eatlead::quit {

class QuitSettings final : public rex::SettingOwner {
 public:
  QuitSettings() : SettingOwner("eatlead_quit") {}

  REX_SETTING(bool, menu_items, true,
              "Add Quit Game to the main menu and Quit to Desktop to the pause menu",
              rex::kLockedInGame);
  // Test triggers, both counted from the moment the front end map is opened. 0 = off.
  REX_SETTING(i32, debug_quit_after_s, 0,
              "Debug: run the menu's quit action this many seconds after the front end loads");
  REX_SETTING(i32, debug_relaunch_after_s, 0,
              "Debug: run the game's own relaunch exit (console op 1) this many seconds after the "
              "front end loads");
};

QuitSettings& Settings();

// TitleApp::OnTitleLaunch: builds the patched menu data and mounts it.
rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title);

// TitleApp::OnTitleExit: true when the title ended because the player chose our quit item, so the
// app should close. Anything else (a relaunch, a crash, an unknown exit) returns false and keeps the
// stock "Title exited" prompt.
bool ShouldCloseOnTitleExit(rex::kernel::TitleExitReason reason);

}  // namespace eatlead::quit
