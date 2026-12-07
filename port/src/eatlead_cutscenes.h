// eatlead - every cutscene skippable (eatlead.always_skippable_cutscenes).
// See notes/qol-flow.md, "Revised design".

#pragma once

#include <rex/setting.h>

namespace rex::ui {
class IUISystem;
}

namespace eatlead::cutscenes {

class CutsceneSettings final : public rex::SettingOwner {
 public:
  CutsceneSettings() : SettingOwner("eatlead_cutscenes") {}

  REX_SETTING(i32, debug_log_hooks_s, 0,
              "Debug: log how often each cutscene hook ran, every this many seconds. 0 = off",
              rex::Range{0, 3600}, rex::kDebugOnly);
};

CutsceneSettings& Settings();

// App::OnInit: adds the on-screen skip prompt. Does nothing without a window.
void OnInit(rex::ui::IUISystem& ui);

}  // namespace eatlead::cutscenes
