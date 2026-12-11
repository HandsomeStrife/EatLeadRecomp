// eatlead - the game's scripts at 60 Hz: the seconds-to-updates uses of UPDATES_PER_SEC get the
// real update rate (allow-list in eatlead_script_rate_logic.h). See notes/60fps.md section 9.

#pragma once

#include <rex/setting.h>

namespace eatlead::script_rate {

class ScriptRateDebugSettings final : public rex::SettingOwner {
 public:
  ScriptRateDebugSettings() : SettingOwner("eatlead_debug") {}

  REX_SETTING(bool, script_rate_fix, true,
              "Debug: give the game's scripts the real update rate where they count seconds in "
              "updates (UPDATES_PER_SEC = 600 / ticks per frame: 60 at 60 fps, 30 at 30; only the "
              "allow-listed references, the rest keep 30). Off keeps the disc's 30 everywhere, which "
              "makes script countdowns (boss button-prompt meters, slow motion, health regen) run "
              "twice as fast at 60 fps",
              rex::kDebugOnly);
  REX_SETTING(bool, log_script_rate, false,
              "Debug: log the UPDATES_PER_SEC the scripts get, which scripts read it (owner and "
              "expression) and how often, and every time scale (slow motion) change",
              rex::kDebugOnly);
  REX_SETTING(bool, script_rate_census, false,
              "Debug: at the first UPDATES_PER_SEC read and the first after each map change, scan "
              "guest memory and log every reference to it with its owner, expression and the value "
              "it gets (a one-off pause of a fraction of a second)",
              rex::kDebugOnly);
};

ScriptRateDebugSettings& DebugSettings();
void Install();  // map-load callback (drops the per-reference cache)

}  // namespace eatlead::script_rate
