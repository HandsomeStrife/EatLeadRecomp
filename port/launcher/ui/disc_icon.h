// eatlead launcher - the game's own icon from the player's disc, for their shortcuts and the window
//
// Once the title has loaded, its title image (a PNG in default.xex) becomes
// %LOCALAPPDATA%\EatLeadRecomp\title.ico, the installer's Start menu and desktop shortcuts point at
// it, and the window and taskbar button show it. eatlead_icon.from_disc (PC Settings, Display)
// switches between it and the port's own icon in eatlead.exe. Windows only: elsewhere the image is
// only checked and logged. See notes/app-icon.md and core/title_icon.h.

#pragma once

#include <rex/setting.h>

namespace rex::kernel {
class TitleRuntime;
}
namespace rex::ui {
class IUISystem;
}

namespace eatlead::launcher {

class DiscIconSettings final : public rex::SettingOwner {
 public:
  DiscIconSettings() : SettingOwner("eatlead_icon") {}

  REX_SETTING(bool, from_disc, true,
              "Game icon from your disc: the Start menu and desktop shortcuts and the game window "
              "show the icon on your Eat Lead disc. Off shows the port's own icon");
};

/** Registered on Windows only, so the PC Settings row is hidden where it would do nothing. */
DiscIconSettings& GetDiscIconSettings();

/** App::OnTitleLaunch: reads the title image and applies the setting, now and on each change. */
void DiscIconOnTitleLaunch(rex::kernel::TitleRuntime& title, rex::ui::IUISystem& ui);

/** App::OnShutdown: stops the shortcut worker. */
void DiscIconShutdown();

}  // namespace eatlead::launcher
