// eatlead - port settings (scope "eatlead")

#pragma once

#include <rex/setting.h>

namespace rex::gpu {
class IGraphicsSystem;
}

namespace eatlead {

class EatleadSettings final : public rex::SettingOwner {
 public:
  EatleadSettings() : SettingOwner("eatlead") {}

  // Every setting here shows in the settings menu: the help text is its description, Allowed lists
  // the choices, and kRequiresRestart marks the ones the game only reads at boot.

  // The engine's own 60Hz mode (settings field +0x10, read by ApplyFrameRate 0x820A19F0 and by
  // CreateDevice at 0x8214EC00). 30 is the retail behaviour, kept for A/B comparison.
  REX_SETTING(i32, fps, 60,
              "Frame rate. 60 runs the engine's own 60 Hz mode; 30 is the original console "
              "behaviour. Applies after a restart",
              rex::Allowed("30", "60"), rex::kRequiresRestart);
  REX_SETTING(bool, log_frame_stats, false,
              "Write ticks per frame, the present interval and fps to the log about once a second");
  // See notes/qol-flow.md.
  REX_SETTING(bool, skip_intro, true,
              "Skip intro movies: boot straight to the title screen without the Legal, D3, VCS/VE "
              "and Dolby movies. Applies after a restart",
              rex::kRequiresRestart);
  REX_SETTING(bool, always_skippable_cutscenes, true,
              "Skippable cutscenes: in a cutscene press START, then Y to skip it; movies skip "
              "with A or START. Off keeps the original rules, where only some cutscenes skip");
};

EatleadSettings& Settings();
void SetGraphics(rex::gpu::IGraphicsSystem* graphics);

}  // namespace eatlead
