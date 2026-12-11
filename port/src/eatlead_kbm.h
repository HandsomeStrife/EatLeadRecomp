// eatlead - keyboard and mouse mode. See notes/kbm.md.

#pragma once

#include <string>
#include <utility>
#include <vector>

#include "eatlead_glyph_sheet.h"

#include <rex/result.h>
#include <rex/setting.h>

namespace rex::hid {
class IInputSystem;
}
namespace rex::ui {
class IUISystem;
}
namespace rex::kernel {
class TitleRuntime;
}

namespace eatlead::kbm {

class KbmSettings final : public rex::SettingOwner {
 public:
  KbmSettings() : SettingOwner("eatlead_kbm") {}

  REX_SETTING(std::string, mode, "auto",
              "Keyboard and mouse: auto (follow the device used last), kbm (always) or pad (off)",
              rex::Allowed("auto", "kbm", "pad"));
  REX_SETTING(std::string, aim, "raw",
              "Mouse aim: raw (the mouse turns the camera directly, like a PC shooter) or stick "
              "(the mouse drives the right stick through the game's own camera curve)",
              rex::Allowed("stick", "raw"));
  REX_SETTING(f64, sensitivity, 0.012,
              "Mouse sensitivity: degrees the view turns per mouse count",
              rex::Range{0.0005, 0.5});
  REX_SETTING(f64, zoom_sensitivity, 0.5,
              "Raw aim: sensitivity multiplier while zoomed (LT / right mouse held)",
              rex::Range{0.05, 2.0});
  REX_SETTING(f64, stick_turn_rate, 55.0,
              "Stick aim: the mouse turn speed (degrees per second) that maps to a fully pushed "
              "right stick; faster mouse movement is clipped to it",
              rex::Range{5.0, 2000.0});
  // Replaced by eatlead_game.invert_aim, which inverts the controller and the mouse together. Kept
  // so a config from an older version loads, and read once: if it was on, invert_aim starts on
  // (eatlead_game_options_logic.h, CarryOver). Older versions still read it after a rollback.
  REX_SETTING(bool, invert_y, false,
              "Old setting, replaced by eatlead_game.invert_aim (read once, to carry the choice "
              "over)",
              rex::kDebugOnly);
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
  REX_SETTING(bool, prompt_icons, true,
              "Show keyboard and mouse keys in the game's button prompts while using them");
  REX_SETTING(std::string, prompt_font, "",
              "Font file for the key labels in prompts (empty: a system bold sans font)",
              rex::kRequiresRestart);
  REX_SETTING(bool, debug_log, false,
              "Debug: log input, camera variables and script constants about once a second");
  REX_SETTING(bool, debug_keys, false,
              "Debug: F8 / F9 turn the camera heading / pitch by 5 degrees for one frame");
  REX_SETTING(std::string, debug_dump_prompts, "",
              "Debug: a folder to write each keyboard and mouse prompt sheet to, as a PNG");
  REX_SETTING(bool, debug_fake_pad, false,
              "Debug: act as if a controller is connected (headless tests have none)",
              rex::kDebugOnly);
  REX_SETTING(bool, debug_auto_nudge, false,
              "Debug: turn the camera heading by 5 degrees every 15 s of gameplay and trace it");
};

KbmSettings& Settings();

// TitleApp::OnInit: registers the key bindings ([eatlead_keys] in the config, editable in F4) and
// starts listening to window input.
rex::Result<void> Init(rex::hid::IInputSystem& input, rex::ui::IUISystem& ui);

// App::OnShutdown (the title has stopped; the input system and settings still exist): removes the
// key bindings and the window listener.
void Shutdown();
// TitleApp::OnTitleLaunch: guest memory for checking the camera before raw aim writes it.
void OnTitleLaunch(rex::kernel::TitleRuntime& title);
// Any thread. True while keyboard and mouse are the device in use (prompts show keys).
bool PromptsWantKbm();
// Any thread. What each button sprite shows for the current bindings.
glyphs::GlyphSet CurrentGlyphSet();
// Any thread. Action and the keys bound to it, for the keyboard and mouse controls panel.
std::vector<std::pair<std::string, std::string>> ControlsList();

}  // namespace eatlead::kbm
