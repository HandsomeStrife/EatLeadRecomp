// eatlead - pause the game when the window loses focus (eatlead.pause_on_focus_loss).
// See notes/qol-flow.md, section d.
//
// The game's own pause menu opens: we press START once, only in gameplay, so the menu and the game's
// own pause rules (PauseDisabled, cutscenes) decide. Muting is the SDK's apu.mute_unfocused, which
// the port turns on by default. Pointer capture needs no code here: the input system frees the
// pointer while the window is unfocused and re-applies the mode the KBM feature asked for when focus
// comes back (InputSystem::GetPointerModeToApply, UISystem RefreshCapture on kFocus).

#include "eatlead_focus.h"

#include <rex/apu/audio_system.h>
#include <rex/logging/log_category.h>
#include <rex/ui/ui_system.h>

#include "eatlead_game_state.h"
#include "eatlead_settings.h"

namespace eatlead::focus {

namespace {

FocusDebugSettings g_debug;
rex::ui::IUISystem* g_ui = nullptr;

bool g_was_focused = true;
bool g_pause_pending = false;

bool Focused() {
  const i32 fake = g_debug.debug_fake_focus_loss_s.Get();
  if (fake > 0 && game_state::SecondsSinceFirstFrame() >= fake) {
    return false;
  }
  return g_ui == nullptr || g_ui->IsFocused();
}

// START opens the pause menu only in a level; on the front end it confirms, in a movie it skips, and
// in a cutscene the content marks skippable it skips too.
bool CanPauseNow(const char** why_not) {
  bool retail_skippable = false;
  if (!game_state::InGameplayMap()) {
    *why_not = "not in a level";
  } else if (!game_state::WorldTicking()) {
    *why_not = "loading or in a menu loop";
  } else if (game_state::Paused()) {
    *why_not = "already paused";
  } else if (game_state::MoviePlaying()) {
    *why_not = "movie";
  } else if (game_state::CutsceneActive(&retail_skippable) && retail_skippable) {
    *why_not = "skippable cutscene";
  } else {
    return true;
  }
  return false;
}

void OnFrame() {
  const bool focused = Focused();
  if (focused != g_was_focused) {
    g_was_focused = focused;
    g_pause_pending = !focused && Settings().pause_on_focus_loss.Get();
    REXLOG_INFO("eatlead: focus: {}{}", focused ? "gained" : "lost",
                g_pause_pending ? ", pause pending" : "");
  }
  if (!g_pause_pending) {
    return;
  }
  const char* why_not = "";
  if (!Settings().pause_on_focus_loss.Get()) {
    g_pause_pending = false;
    return;
  }
  if (CanPauseNow(&why_not)) {
    g_pause_pending = false;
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
