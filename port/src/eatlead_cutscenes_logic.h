// eatlead - the cutscene skip state machine, without the SDK, so it can be unit tested
// (port/tests/cutscenes_logic_test.cpp). eatlead_cutscenes.cpp feeds it from the game hooks.
//
// The flow: START opens the game's pause menu in a cutscene. Y there asks for a skip: we press B to
// close the menu (ClosingMenu), and once the game runs again the skip is pending (SkipPending), which
// opens CinematicSkip's gates for the game's own fast-forward. Nothing else ever opens them, so START
// alone keeps pausing.

#pragma once

#include <cstdint>
#include <string>

#include "eatlead_strings.h"

namespace eatlead::cutscenes {

enum class SkipState { kIdle, kClosingMenu, kSkipPending };

enum class Prompt : int { kNone, kPauseThenY, kYInPause, kStartSkips, kMovieSkip };

// The buttons the prompts name, as the player knows them: the pad letters on a pad, the keys bound
// to them on keyboard and mouse (eatlead_settings_menu PromptKey).
struct PromptKeys {
  std::string a = "A";
  std::string start = "START";
  std::string y = "Y";
};

// The prompt's text in the game's language: "<button>  <action>". Empty for kNone.
inline std::string PromptText(Prompt prompt, Lang lang, const PromptKeys& keys) {
  const auto line = [](const std::string& button, std::string_view action) {
    return button + "  " + std::string(action);
  };
  const auto then = [&](const std::string& first, const std::string& second) {
    return Fill(Fill(Tr(lang, "prompt.then"), "first", first), "second", second);
  };
  switch (prompt) {
    case Prompt::kPauseThenY:
      return line(then(keys.start, keys.y), Tr(lang, "prompt.skip_cutscene"));
    case Prompt::kYInPause:
      return line(keys.y, Tr(lang, "prompt.skip_cutscene"));
    case Prompt::kStartSkips:
      return line(keys.start, Tr(lang, "prompt.skip_cutscene"));
    case Prompt::kMovieSkip:
      return line(keys.a + " / " + keys.start, Tr(lang, "prompt.skip"));
    case Prompt::kNone:
      break;
  }
  return {};
}

struct PollResult {
  uint16_t inject = 0;       // buttons to OR into this poll
  bool show_prompt = false;  // set prompt until prompt_until_ms
  Prompt prompt = Prompt::kNone;
  int64_t prompt_until_ms = 0;
};

class SkipMachine {
 public:
  static constexpr uint16_t kButtonStart = 0x0010;
  static constexpr uint16_t kButtonB = 0x2000;
  static constexpr uint16_t kButtonY = 0x8000;
  static constexpr uint16_t kButtonsAny = 0xF3FF;

  // Polls we hold B to close the pause menu. The menu acts on the press, the release follows.
  static constexpr int kCloseMenuPolls = 2;
  // The world tick stops in a modal menu loop. A gap this long counts as paused, but only right
  // after START, so a streaming hitch never does.
  static constexpr int64_t kModalPauseGapMs = 500;
  static constexpr int64_t kStartBeforeGapMs = 250;
  static constexpr int64_t kPausePromptMs = 150;
  // The two timeouts take both this long and this many polls of the active pad (the same at 60
  // frames a second), so on a slow machine they last as long in game time and a Y skip is not
  // given up while the menu is still closing or CinematicSkip is still counting.
  static constexpr int64_t kCloseMenuTimeoutMs = 2000;
  static constexpr int kCloseMenuTimeoutPolls = 120;
  // CinematicSkip waits until 1.5 s into the cutscene, so a pending skip lives a little longer.
  static constexpr int64_t kSkipPendingTimeoutMs = 3000;
  static constexpr int kSkipPendingTimeoutPolls = 180;
  static constexpr int64_t kHintMs = 4000;

  // World tick (game thread, every gameplay frame, also while paused). `paused` is the game's own
  // flag: level flag 0x20 or the pause stack.
  void OnWorldTick(int64_t now, bool enabled, bool paused, bool in_cutscene) {
    last_world_tick_ = now;
    have_world_tick_ = true;
    paused_latched_ = paused;
    if (!enabled) {
      Reset(now);
      return;
    }
    ExpireTimeouts(now);
    if (state_ == SkipState::kClosingMenu && !paused) {
      Set(SkipState::kSkipPending, now, "pause menu closed");
    } else if (state_ == SkipState::kSkipPending && !in_cutscene) {
      Set(SkipState::kIdle, now, "cutscene ended before the skip");
    }
  }

  // After each poll of the active pad (runs in every loop, modal menus included). `buttons` is
  // what the player is holding.
  PollResult OnPadPoll(int64_t now, bool enabled, bool in_cutscene, bool retail_skippable,
                       bool movie_playing, uint16_t buttons) {
    const uint16_t pressed = buttons & ~last_buttons_;
    last_buttons_ = buttons;
    ++polls_in_state_;
    PollResult out;
    if (!enabled) {
      Reset(now);
      return out;
    }
    ExpireTimeouts(now);
    if (movie_playing) {
      return out;  // PlayMovie handles its own skip
    }
    if (in_cutscene != in_cutscene_) {
      in_cutscene_ = in_cutscene;
      skipped_this_cutscene_ = false;
      start_pressed_at_ = kNever;
      hint_until_ = in_cutscene ? now + kHintMs : 0;
      if (!in_cutscene) {
        close_menu_polls_ = 0;  // never carry a B press into gameplay or the next cutscene
        if (state_ != SkipState::kIdle) {
          Set(SkipState::kIdle, now, "cutscene ended");
        }
      }
    }
    if (!in_cutscene) {
      return out;
    }
    if (pressed & kButtonStart) {
      start_pressed_at_ = now;
    }
    const bool paused = Paused(now);

    if (close_menu_polls_ > 0) {
      --close_menu_polls_;
      out.inject = kButtonB;
    } else if (paused && state_ == SkipState::kIdle && (pressed & kButtonY)) {
      close_menu_polls_ = kCloseMenuPolls;
      Set(SkipState::kClosingMenu, now, "Y in the pause menu");
    }

    const bool hints = state_ == SkipState::kIdle && !skipped_this_cutscene_;
    if (hints && (pressed & kButtonsAny)) {
      hint_until_ = now + kHintMs;
    }
    if (hints && paused) {
      out.show_prompt = true;
      out.prompt = Prompt::kYInPause;
      out.prompt_until_ms = now + kPausePromptMs;
    } else if (hints && now < hint_until_) {
      out.show_prompt = true;
      out.prompt = retail_skippable ? Prompt::kStartSkips : Prompt::kPauseThenY;
      out.prompt_until_ms = hint_until_;
    }
    return out;
  }

  // CinematicSkip's skippable gate and skip trigger: forced open only for a skip the player asked
  // for with Y.
  bool ForceSkip(bool enabled) const { return enabled && state_ == SkipState::kSkipPending; }

  // CinematicSkip passed every gate and starts the fast-forward (ours or the retail START skip).
  void OnSkipStarted(int64_t now) {
    skipped_this_cutscene_ = true;
    hint_until_ = 0;
    if (state_ != SkipState::kIdle) {
      Set(SkipState::kIdle, now, "skip started");
    }
  }

  SkipState state() const { return state_; }

  // The reason for the last state change, once; nullptr when nothing changed since the last call.
  const char* TakeTransition() {
    const char* why = transition_;
    transition_ = nullptr;
    return why;
  }

 private:
  static constexpr int64_t kNever = INT64_MIN / 2;

  bool Paused(int64_t now) const {
    if (paused_latched_) {
      return true;
    }
    // A modal pause menu loop: the world tick stopped right after the player pressed START.
    return have_world_tick_ && now - last_world_tick_ >= kModalPauseGapMs &&
           start_pressed_at_ >= last_world_tick_ - kStartBeforeGapMs;
  }

  // Timeouts come first, in both hooks, so a stale request can never fire later.
  void ExpireTimeouts(int64_t now) {
    if (state_ == SkipState::kClosingMenu && now - state_since_ > kCloseMenuTimeoutMs &&
        polls_in_state_ > kCloseMenuTimeoutPolls) {
      close_menu_polls_ = 0;
      Set(SkipState::kIdle, now, "pause menu did not close, gave up");
    } else if (state_ == SkipState::kSkipPending && now - state_since_ > kSkipPendingTimeoutMs &&
               polls_in_state_ > kSkipPendingTimeoutPolls) {
      Set(SkipState::kIdle, now, "skip did not start, gave up");
    }
  }

  void Reset(int64_t now) {
    close_menu_polls_ = 0;
    hint_until_ = 0;
    in_cutscene_ = false;
    skipped_this_cutscene_ = false;
    start_pressed_at_ = kNever;
    if (state_ != SkipState::kIdle) {
      Set(SkipState::kIdle, now, "setting turned off");
    }
  }

  void Set(SkipState state, int64_t now, const char* why) {
    state_ = state;
    state_since_ = now;
    polls_in_state_ = 0;
    transition_ = why;
  }

  SkipState state_ = SkipState::kIdle;
  int64_t state_since_ = 0;
  int polls_in_state_ = 0;  // pad polls since the last state change
  const char* transition_ = nullptr;
  bool paused_latched_ = false;
  bool have_world_tick_ = false;
  int64_t last_world_tick_ = 0;
  uint16_t last_buttons_ = 0;
  int close_menu_polls_ = 0;
  bool in_cutscene_ = false;
  bool skipped_this_cutscene_ = false;
  int64_t start_pressed_at_ = kNever;
  int64_t hint_until_ = 0;
};

}  // namespace eatlead::cutscenes
