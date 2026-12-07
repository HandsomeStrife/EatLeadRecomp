// eatlead - pause the game when the window loses focus (eatlead.pause_on_focus_loss).
// See notes/qol-flow.md, section d.
//
// The game's own pause menu opens: we press START once, only where START means pause (plain gameplay,
// with the player camera running, or a cutscene the content does not let START skip); see
// eatlead_focus_logic.h. Muting is the SDK's apu.mute_unfocused, which
// the port turns on by default. Pointer capture needs no code here: the input system frees the
// pointer while the window is unfocused and re-applies the mode the KBM feature asked for when focus
// comes back (InputSystem::GetPointerModeToApply, UISystem RefreshCapture on kFocus).

#include "eatlead_focus.h"

#include "eatlead_focus_logic.h"

#include <rex/apu/audio_system.h>
#include <rex/logging/log_category.h>
#include <rex/ui/ui_system.h>

#include "eatlead_game_state.h"
#include "eatlead_settings.h"

namespace eatlead::focus {

namespace {

FocusDebugSettings g_debug;
rex::ui::IUISystem* g_ui = nullptr;

FocusPause g_pause;

bool Focused() {
  const i32 fake = g_debug.debug_fake_focus_loss_s.Get();
  if (fake > 0 && game_state::SecondsSinceFirstFrame() >= fake) {
    return false;
  }
  return g_ui == nullptr || g_ui->IsFocused();
}

PauseInputs ReadInputs() {
  PauseInputs in;
  in.in_level = game_state::InGameplayMap();
  in.world_ticking = game_state::WorldTicking();
  in.paused = game_state::Paused();
  in.movie = game_state::MoviePlaying();
  in.gameplay_camera = game_state::GameplayCameraActive();
  in.cutscene = game_state::CutsceneActive(&in.cutscene_skippable);
  return in;
}

void OnFrame() {
  const FocusPause::Result result =
      g_pause.OnFrame(Focused(), Settings().pause_on_focus_loss.Get(), ReadInputs());
  switch (result.event) {
    case FocusPause::Event::kLost:
      REXLOG_INFO("eatlead: focus: lost");
      break;
    case FocusPause::Event::kLostPending:
      REXLOG_INFO("eatlead: focus: lost, pause pending");
      break;
    case FocusPause::Event::kGained:
      REXLOG_INFO("eatlead: focus: gained");
      break;
    case FocusPause::Event::kNone:
      break;
  }
  if (result.press_start) {
    game_state::PressButtons(game_state::kStart);
    REXLOG_INFO("eatlead: focus: pressed START to pause ({})", game_state::CurrentMap());
  }
}

}  // namespace

FocusDebugSettings& DebugSettings() {
  return g_debug;
}

void OnConfigure(rex::apu::IAudioSystem& audio) {
  // Title layer: the player's config file and command line still win.
  if (auto set = audio.GetSettings().mute_unfocused.Set(true); !set) {
    REXLOG_WARN("eatlead: focus: cannot default apu.mute_unfocused, {}", set.error().message);
  }
}

void Install(rex::ui::IUISystem& ui) {
  g_ui = &ui;
  game_state::AddFrameCallback(OnFrame);
}

}  // namespace eatlead::focus
