// eatlead - pause the game when the window loses focus (eatlead.pause_on_focus_loss).
// See notes/qol-flow.md, section d.

#pragma once

#include <rex/setting.h>

namespace rex::apu {
class IAudioSystem;
}
namespace rex::ui {
class IUISystem;
}

namespace eatlead::focus {

class FocusDebugSettings final : public rex::SettingOwner {
 public:
  FocusDebugSettings() : SettingOwner("eatlead_focus") {}

  REX_SETTING(i32, debug_fake_focus_loss_s, 0,
              "Debug: act as if the window lost focus this many seconds after the first frame. "
              "0 = off",
              rex::Range{0, 3600}, rex::kDebugOnly);
};

FocusDebugSettings& DebugSettings();

// App::OnConfigure: makes muting while unfocused (apu.mute_unfocused) the port's default.
void OnConfigure(rex::apu::IAudioSystem& audio);

// App::OnInit: starts watching the window focus.
void Install(rex::ui::IUISystem& ui);

}  // namespace eatlead::focus
