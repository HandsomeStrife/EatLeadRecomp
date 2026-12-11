// eatlead - the game's own options (Invert Aim Pitch, Aim Speed, the Effects, Music, Voice and
// Interface volumes, Gamma) as port settings, shown in PC Settings and the same in every save slot.
// The game keeps them in the save's profile; the port never writes the profile, it answers the
// game's reads of these values with its own (a hook on the profile's one read function), and
// applies a change at once: the camera reads them every frame, gamma is the game's own two stores,
// and the volumes rerun the game's own AudioSetupFromProfile script function.
// eatlead_game.use_game_options_screen turns all of it off together and gives back the game's
// Options screen. See notes/options-merge.md and eatlead_game_options_logic.h.

#pragma once

#include <string>

#include <rex/ppc/context.h>
#include <rex/setting.h>
#include <rex/types.h>

namespace rex::kernel {
class TitleRuntime;
}

namespace eatlead::game_options {

class GameOptionsSettings final : public rex::SettingOwner {
 public:
  GameOptionsSettings() : SettingOwner("eatlead_game") {}

  REX_SETTING(bool, invert_aim, false,
              "Invert vertical aim, with the controller and the mouse: up looks down");
  REX_SETTING(f64, aim_speed, 0.75,
              "Controller aim speed: how fast the right stick turns the camera (the game's Aim "
              "Speed; the mouse has its own sensitivity)",
              rex::Range{0.25, 1.25});
  REX_SETTING(f64, effects_volume, 0.75, "Effects volume", rex::Range{0.0, 1.0});
  REX_SETTING(f64, music_volume, 0.75, "Music volume", rex::Range{0.0, 1.0});
  REX_SETTING(f64, voice_volume, 0.75, "Voice volume", rex::Range{0.0, 1.0});
  REX_SETTING(f64, interface_volume, 0.75, "Interface volume (menu sounds)", rex::Range{0.0, 1.0});
  REX_SETTING(f64, gamma, 0.40, "Brightness: the game's gamma (0.4 is the game's default)",
              rex::Range{0.0, 1.0});
  REX_SETTING(bool, use_game_options_screen, false,
              "Use the game's own Options screen instead of these settings. Its values are kept "
              "in each save slot and are not shared with PC Settings");
  // Set once the player's values were carried over from their profile, so it happens only once.
  REX_SETTING(bool, carried_over, false,
              "Set once the game options were carried over from the save's profile (clear it to "
              "carry them over again at the next start)",
              rex::kDebugOnly);
  REX_SETTING(bool, debug_log, false,
              "Debug: log the game's reads of these options, the gamma and volume applies, and "
              "the Controller Layout walk",
              rex::kDebugOnly);
};

GameOptionsSettings& Settings();

// TitleApp::OnTitleLaunch: the listeners, the frame callback and a small guest block.
void OnTitleLaunch(rex::kernel::TitleRuntime& title);

// Whether the port's settings hold the options (use_game_options_screen is off). Any thread.
bool Active();

// The Invert Aim Pitch the game is using now (ours, or the profile's with the game's own screen),
// for the mouse's raw aim, which bypasses the game's. Game thread (it may read the profile).
bool InvertPitch(u8* base);

// A ShowDialog op as text (its ToString), for telling dialogs apart. Game thread, from a hook.
std::string OpText(PPCContext& ctx, u8* base, u32 op);
enum class DialogName : u8 { kOther, kOptions, kControllerLayout, kTitle };
DialogName ClassifyDialog(const std::string& op_text);

// The dialog-op listener's question for the game's Options dialog (DG_Options) about to show:
// true when PC Settings should open instead and the op be consumed, false with the game's own
// screen. (The Controller Layout walk's own DG_Options is answered by OnDialogShown.) Game thread.
bool ShouldReplaceOptions();

// The PC Settings row "Controller layout": the panel has closed; walk to the game's screen. Back
// out, only B reaches the game until its Options has closed (LayoutWalk).
void StartControllerLayout();
// The dialog-op listener (eatlead_settings_menu.cpp) saw a dialog show, or a Hide op run, for that
// walk. OnDialogShown returns true for the one DG_Options the walk asked for: it must be shown, not
// replaced by PC Settings. Game thread.
bool OnDialogShown(DialogName name);
void OnDialogHidden(PPCContext& ctx, u8* base, u32 op);

// From the save-op hook (eatlead_resume.cpp), after the game ran op `number`. Game thread.
void AfterSaveOp(int number);

}  // namespace eatlead::game_options
