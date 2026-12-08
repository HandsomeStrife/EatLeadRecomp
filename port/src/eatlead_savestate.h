// eatlead - SPIKE (spike/savestate only): dump committed guest memory to a file, and write a dump back
// into a fresh run, to test a same-level heap restore. See notes/savestate.md, section 5.
#pragma once

#include <string>

#include <rex/setting.h>
#include <rex/types.h>

namespace eatlead::savestate {

class SavestateSettings final : public rex::SettingOwner {
 public:
  SavestateSettings() : SettingOwner("eatlead_savestate") {}

  REX_SETTING(std::string, dir, "", "Spike: folder for the dumps (empty: off)", rex::kDebugOnly);
  REX_SETTING(std::string, dump, "",
              "Spike: set to a new name to dump guest memory to <dir>/<name>.bin on the next tick",
              rex::kDebugOnly);
  REX_SETTING(std::string, restore, "",
              "Spike: set to a name to write <dir>/<name>.bin back on the next tick",
              rex::kDebugOnly);
  REX_SETTING(std::string, restore_skip, "stacks,pcr,kthread,functable",
              "Spike: what a restore leaves alone: stacks, pcr, kthread, functable, xex, physical, "
              "system (comma list)",
              rex::kDebugOnly);
  REX_SETTING(std::string, restore_skip_ranges, "",
              "Spike: guest ranges a restore leaves alone, hex lo-hi pairs, comma separated",
              rex::kDebugOnly);
  REX_SETTING(std::string, keep_fresh_words, "",
              "Spike: guest words (hex, comma separated) a restore puts back to this run's values",
              rex::kDebugOnly);
  REX_SETTING(bool, rebase_fence, false,
              "Spike: after a restore, move the fresh D3D device's next fence up to the captured one",
              rex::kDebugOnly);
  REX_SETTING(bool, probe_log, false, "Spike: log player state once a second in a level",
              rex::kDebugOnly);
};

SavestateSettings& Settings();
void Install();

}  // namespace eatlead::savestate
