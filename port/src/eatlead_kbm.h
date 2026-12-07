// eatlead - keyboard and mouse mode. See notes/kbm.md.

#pragma once

#include <string>

#include <rex/result.h>
#include <rex/setting.h>

namespace rex::hid {
class IInputSystem;
}
namespace rex::ui {
class IUISystem;
}

namespace eatlead::kbm {

class KbmSettings final : public rex::SettingOwner {
 public:
  KbmSettings() : SettingOwner("eatlead_kbm") {}

  REX_SETTING(std::string, mode, "auto",
              "Keyboard and mouse: auto (follow the device used last), kbm (always) or pad (off)",
              rex::Allowed("auto", "kbm", "pad"));
  REX_SETTING(std::string, aim, "stick",
              "Mouse aim: stick (the mouse drives the right stick through the game's own camera "
              "curve) or raw (the mouse turns the camera directly, experimental)",
              rex::Allowed("stick", "raw"));
  REX_SETTING(f64, sensitivity, 3.0,
              "Mouse sensitivity: degrees turned per mouse count, in units of 0.022 degrees",
              rex::Range{0.05, 20.0});
  REX_SETTING(f64, stick_turn_rate, 240.0,
              "Stick aim: the mouse turn speed (degrees per second) that maps to a fully pushed "
              "right stick",
              rex::Range{30.0, 2000.0});
  REX_SETTING(bool, invert_y, false,
              "Invert mouse up/down (applied on top of the game's Invert Aim Pitch option)");
  REX_SETTING(bool, aim_assist, false, "Keep the game's aim assist while aiming with the mouse");
  REX_SETTING(f64, walk_scale, 0.45, "How far the Walk key pushes the left stick (run is 1.0)",
              rex::Range{0.1, 1.0});
  // Bare modifier keys, which binding text cannot name: the eatlead_keys binding each one also
  // presses ("none" for nothing).
#define EATLEAD_KBM_BINDING_NAMES                                                              \
  rex::Allowed("none", "a", "b", "x", "y", "lb", "rb", "lt", "rt", "l3", "r3", "start", "back", \
               "dpad_up", "dpad_down", "dpad_left", "dpad_right", "move_forward", "move_back",  \
               "move_left", "move_right", "walk")
  REX_SETTING(std::string, shift, "lb", "Shift key: the eatlead_keys binding it presses (sprint)",
              EATLEAD_KBM_BINDING_NAMES);
  REX_SETTING(std::string, ctrl, "l3", "Ctrl key: the eatlead_keys binding it presses (crouch)",
              EATLEAD_KBM_BINDING_NAMES);
  REX_SETTING(std::string, alt, "walk", "Alt key: the eatlead_keys binding it presses (walk)",
              EATLEAD_KBM_BINDING_NAMES);
#undef EATLEAD_KBM_BINDING_NAMES
  REX_SETTING(bool, debug_log, false,
              "Debug: log input, camera variables and script constants about once a second");
  REX_SETTING(bool, debug_keys, false,
              "Debug: F8 / F9 turn the camera heading / pitch by 5 degrees for one frame");
  REX_SETTING(bool, debug_auto_nudge, false,
              "Debug: turn the camera heading by 5 degrees every 15 s of gameplay and trace it");
};

KbmSettings& Settings();

// TitleApp::OnInit: registers the key bindings ([eatlead_keys] in the config, editable in F4) and
// starts listening to window input.
rex::Result<void> Init(rex::hid::IInputSystem& input, rex::ui::IUISystem& ui);

}  // namespace eatlead::kbm
