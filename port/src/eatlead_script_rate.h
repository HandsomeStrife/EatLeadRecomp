// eatlead - the game's scripts at 60 Hz: UPDATES_PER_SEC follows the real update rate.
// See notes/60fps.md, "Script frame counts (QTE speed)".

#pragma once

#include <rex/setting.h>

namespace eatlead::script_rate {

class ScriptRateDebugSettings final : public rex::SettingOwner {
 public:
  ScriptRateDebugSettings() : SettingOwner("eatlead_debug") {}

  REX_SETTING(bool, script_rate_fix, true,
              "Debug: give the game's scripts the real update rate (UPDATES_PER_SEC = 600 / ticks "
              "per frame: 60 at 60 fps, 30 at 30). Off keeps the disc's 30, which makes script "
              "countdowns (boss button-prompt meters, slow motion, health regen) run twice as fast "
              "at 60 fps",
              rex::kDebugOnly);
  REX_SETTING(bool, log_script_rate, false,
              "Debug: log the UPDATES_PER_SEC the scripts get, which scripts read it and how often, "
              "and every time scale (slow motion) change",
              rex::kDebugOnly);
};

ScriptRateDebugSettings& DebugSettings();

}  // namespace eatlead::script_rate
