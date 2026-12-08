// eatlead - synthetic presses on the active pad, for port features and headless tests.

#pragma once

#include <string>

#include <rex/setting.h>
#include <rex/types.h>

namespace eatlead::pad_inject {

class PadInjectSettings final : public rex::SettingOwner {
 public:
  PadInjectSettings() : SettingOwner("eatlead_debug") {}

  // "seconds:button[/polls],..." counted from the first pad poll; buttons are a b x y start back
  // lb rb up down left right, plus lt rt (triggers fully pressed) and ls_up/ls_down/ls_left/
  // ls_right, rs_up/... (sticks fully pushed). A press lasts 2 polls unless
  // "/polls" holds it longer. Drives the headless tests (port/tests/README.md).
  REX_SETTING(std::string, pad_script, "",
              "Debug: synthetic pad presses, e.g. \"3:start,6:a\" (seconds after the first poll)",
              rex::kDebugOnly);
};

PadInjectSettings& Settings();

// Presses the buttons (XINPUT_GAMEPAD bits) on the active pad for this many polls. Any thread.
void PressButtons(u16 buttons, int polls = 2);

}  // namespace eatlead::pad_inject
