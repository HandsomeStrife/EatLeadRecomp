// eatlead - synthetic presses on the active pad, for port features and headless tests.

#pragma once

#include <string>

#include <rex/setting.h>
#include <rex/types.h>

namespace eatlead::pad_inject {

class PadInjectSettings final : public rex::SettingOwner {
 public:
  PadInjectSettings() : SettingOwner("eatlead_debug") {}

  // "seconds:button,..." counted from the first pad poll; buttons are a b x y start back lb rb up
  // down left right. Drives the menus in the headless tests (port/tests/README.md).
  REX_SETTING(std::string, pad_script, "",
              "Debug: synthetic pad presses, e.g. \"3:start,6:a\" (seconds after the first poll)",
              rex::kDebugOnly);
};

PadInjectSettings& Settings();

// Presses the buttons (XINPUT_GAMEPAD bits) on the active pad for this many polls. Any thread.
void PressButtons(u16 buttons, int polls = 2);

}  // namespace eatlead::pad_inject
