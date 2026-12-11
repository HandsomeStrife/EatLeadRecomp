// eatlead - port settings (scope "eatlead")

#pragma once

#include <string>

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
  REX_SETTING(bool, auto_skip_cutscenes, false,
              "Skip cutscenes automatically: every in-game cutscene, and every cutscene that "
              "follows it, skips without a button press. Fights with button prompts still play. "
              "Movies and the intro logos follow Skip intro movies and Skippable cutscenes");
  // See notes/qol-flow.md, "Flow".
  REX_SETTING(bool, no_min_load_time, true,
              "Faster level loads: drop the 2 second minimum the game holds every loading screen. "
              "Applies after a restart",
              rex::kRequiresRestart);
  REX_SETTING(bool, no_save_message_hold, true,
              "Faster saves: drop the 1 second the game holds the saving message after the save "
              "is done");
  REX_SETTING(bool, pause_on_focus_loss, true,
              "Pause when the window loses focus: opens the game's pause menu when you switch to "
              "another window during play (also when you click another monitor). Muting is the "
              "separate apu.mute_unfocused setting");
  // See notes/savestate.md section 3 and eatlead_resume_logic.h.
  REX_SETTING(bool, resume_on_launch, false,
              "Resume where you left off: at start-up, go through the game's own Continue to your "
              "last checkpoint. Hold Shift or BACK while the game starts to go to the menu "
              "instead. Applies at the next start",
              rex::kRequiresRestart);
  // Test harness, notes/autoplay.md. Off (and inert) when empty.
  REX_SETTING(std::string, autoplay, "",
              "Test harness: path of an autoplay script to run at launch (empty: off)",
              rex::kLockedInGame);
  // See notes/fov-subtitles.md.
  REX_SETTING(i32, fov, 60,
              "Field of view: the gameplay camera's horizontal FOV in degrees (60 is the original). "
              "Zoom keeps its magnification; cutscenes and menus keep theirs",
              rex::Range{50, 110});
};

EatleadSettings& Settings();
void SetGraphics(rex::gpu::IGraphicsSystem* graphics);

}  // namespace eatlead
