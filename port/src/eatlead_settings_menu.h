// eatlead - the PC Settings menu: an ImGui panel styled like the game's menus, over the game,
// driven by the pad (and the keyboard through the keyboard and mouse layer) and the mouse. The
// model is eatlead_settings_menu_logic.h; this side reaches the settings registry, isolates the
// game's input while the panel is open, draws it, captures keys and restarts the app.
// See notes/settings-menu.md.

#pragma once

#include <rex/result.h>
#include <rex/setting.h>

namespace rex::hid {
class IInputSystem;
}
namespace rex::kernel {
class TitleRuntime;
}
namespace rex::ui {
class IUISystem;
}

namespace eatlead::settings_menu {

class SettingsMenuSettings final : public rex::SettingOwner {
 public:
  SettingsMenuSettings() : SettingOwner("eatlead_settings_menu") {}

  REX_SETTING(i32, debug_open_after_s, 0,
              "Debug: open the PC Settings menu this many seconds after the front end (title "
              "and menus) loads. 0 = off",
              rex::Range{0, 3600}, rex::kDebugOnly);
};

SettingsMenuSettings& Settings();

// TitleApp::OnInit (UI thread): the panel's font, and the input system for key capture.
void InitUi(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input);

// TitleApp::OnTitleLaunch, after the other pad filters are added (this one must run last): the
// game's language and the input isolation filter.
rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title);

enum class Origin { kDebug, kOptionsRow };

// Opens the panel. Any thread.
//
// The seam for the "PC Settings" row in the game's Options dialog (DG_Options, after PR #4): a
// dialog-op listener that recognises that row's ShowDialog op calls Open(Origin::kOptionsRow) and
// consumes the op, so the game shows nothing and stays in Options with the row focused; closing
// the panel returns there. Until then eatlead_settings_menu.debug_open_after_s opens it.
void Open(Origin origin);

// Any thread. While open, the game sees no pad input (buttons, triggers, sticks) and the keyboard
// and mouse layer must not move the camera.
bool IsOpen();

}  // namespace eatlead::settings_menu
