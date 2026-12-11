// eatlead - the cutscene skip state machine, without the SDK, so it can be unit tested
// (port/tests/cutscenes_logic_test.cpp). eatlead_cutscenes.cpp feeds it from the game hooks.
//
// The flow: START opens the game's pause menu in a cutscene. Y there asks for a skip: we press B to
// close the menu (ClosingMenu), and once the game runs again the skip is pending (SkipPending), which
// opens CinematicSkip's gates for the game's own fast-forward. Nothing else ever opens them, so START
// alone keeps pausing.
//
// Playtest round 2 (notes/qol-flow.md, "Chains, auto-skip, QTEs"):
// - Classify() is the one rule for "is this a skippable cutscene?". A QTE (a boss-melee button
//   prompt fight, listed by its .cin) never is, and neither is a cinematic the player keeps control
//   through (background dialogue: the gameplay camera still runs) or one the game's own skip cannot
//   run in (the level is not held in cinematic mode).
// - One skip skips the chain: after a skip, every cutscene that follows is skipped too, until the
//   player has control again (gameplay camera), a QTE or a movie starts, or the game pauses outside
//   a cutscene (a tutorial popup).
// - eatlead.auto_skip_cutscenes skips every cutscene, and so every chain, without input.
// - Where the game does not open its pause menu on START (it disables pause in some sequences),
//   the prompt changes to "START  Skip cutscene" and the next START skips.

#pragma once

#include <cstdint>
#include <string>

#include "eatlead_strings.h"

namespace eatlead::cutscenes {

enum class SkipState { kIdle, kClosingMenu, kSkipPending };

// What the running cinematic is, for the skip.
enum class Scene : int {
  kNone,        // no cinematic
  kCutscene,    // the player has lost control to it: the prompt, the skip, chains, auto-skip
  kQte,         // a button-prompt fight: never skipped, no prompt
  kBackground,  // the player keeps control (background dialogue), or the game cannot skip it
};

// Level flags (the level object's +0x168) that CinematicSkip 0x8225F3A8 reads.
inline constexpr uint32_t kLevelLoading = 0x2;          // CinematicSkip stays out
inline constexpr uint32_t kLevelInCinematic = 0x1000;   // set by play-cinematic 0x822518D8
inline constexpr uint32_t kLevelCinematicSkips = 0x4000;  // the playing cinematic's skip byte
inline constexpr uint32_t kLevelSkipping = 0x10000;     // the fast-forward is running
inline constexpr uint32_t kLevelChained = 0x200000;     // a queued cinematic follows

// CinematicSkip's own test on the level flags, before it looks at the cinematic: the level is held
// in cinematic mode (or a queued one follows), not loading, and no skip is running yet.
inline bool LevelAllowsSkip(uint32_t flags) {
  if (flags & (kLevelLoading | kLevelSkipping)) {
    return false;
  }
  return ((flags & kLevelInCinematic) && (flags & kLevelCinematicSkips)) || (flags & kLevelChained);
}

// Every quick-time event in the game, by its .cin file name (the 8-byte handle the cine manager
// holds at +0x30). All but the last run the boss-melee prompts (DG_BossMelee: StartDPrompt,
// StartOPrompt, StartFinalPrompt, Finish_Success, Finish_Failure); the last runs a melee combo with
// input windows (WaitForPlayerInput, InputWindow_Start). The list and how it was found:
// notes/qol-flow.md, "QTEs".
inline constexpr uint64_t kQteCinematics[] = {
    0x9635A88BAF3F8323,  // Lvl1_mid1_Cine_02     level 1
    0x518FE4F50BFB67C2,  // Lvl1_mid2_Cine_02     level 1
    0x95EA186A4C7E399B,  // Lvl3_mid8             level 3
    0xD2D7522E914EB6B3,  // Lvl3_Boss_Sting       level 3 boss
    0xC78B78DCEA203720,  // Boss_Sting1           level 3 boss
    0x278ED325D4DD26A9,  // Lvl4_Mid3_01          level 4
    0x532977AE29E10A0C,  // Lvl4_Mid3_Boss        level 4 boss
    0x21B8C46DA4F4E4BE,  // Lvl4_Mid5_BossFight   level 4 boss
    0x5E1AE0B12ECD80FA,  // Boss_Tang_Final       final boss
    0x0F82100A4FC9D087,  // CS_BillMoves_Sniper01 sniper level, melee combo
};

inline bool IsQteCinematic(uint64_t handle) {
  if (handle == 0) {
    return false;
  }
  for (uint64_t qte : kQteCinematics) {
    if (qte == handle) {
      return true;
    }
  }
  return false;
}

struct SceneInputs {
  bool cinematic = false;        // a cine manager with a controller (game_state::ActiveCineManager)
  uint64_t handle = 0;           // its .cin handle
  bool qte_prompt = false;       // the boss-melee prompt dialog was shown during this cinematic
  bool gameplay_camera = false;  // the player camera ran in the last 150 ms
  uint32_t level_flags = 0;
};

inline Scene Classify(const SceneInputs& in) {
  if (!in.cinematic) {
    return Scene::kNone;
  }
  if (in.qte_prompt || IsQteCinematic(in.handle)) {
    return Scene::kQte;
  }
  if (in.gameplay_camera || !LevelAllowsSkip(in.level_flags)) {
    return Scene::kBackground;
  }
  return Scene::kCutscene;
}

inline const char* SceneName(Scene scene) {
  switch (scene) {
    case Scene::kNone:
      return "none";
    case Scene::kCutscene:
      return "cutscene";
    case Scene::kQte:
      return "QTE";
    case Scene::kBackground:
      return "background";
  }
  return "?";
}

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

// What the pad poll hook knows each poll.
struct PollInputs {
  bool enabled = false;    // always_skippable_cutscenes or auto_skip_cutscenes
  bool auto_skip = false;  // auto_skip_cutscenes
  Scene scene = Scene::kNone;
  uint64_t handle = 0;     // the running cinematic's .cin handle, 0 when none
  bool retail_skippable = false;
  bool movie_playing = false;
  bool player_control = false;  // the gameplay camera ran in the last 150 ms
  uint16_t buttons = 0;         // what the player is holding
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
  // START opened no pause menu when the game ran on unpaused this long, for this many world ticks
  // (the pause flag is up within a tick or two of the press where the game allows it).
  static constexpr int64_t kPauseRefusedMs = 500;
  static constexpr int kPauseRefusedTicks = 8;
  // The game ignores START for a moment after its pause menu closes (seen headless: START 130 ms
  // after the unpause opened nothing, the next one paused). A START that soon proves nothing.
  static constexpr int64_t kAfterUnpauseMs = 1000;
  // A chain of cutscenes ends once the player has had control this long (the gameplay camera runs
  // for a moment between two cutscenes a level script plays one after the other), or when no
  // cutscene has run for this long (a load, a menu the game opened).
  static constexpr int64_t kChainControlMs = 1500;
  static constexpr int64_t kChainGapMs = 10000;

  // World tick (game thread, every gameplay frame, also while paused). `paused` is the game's own
  // flag: level flag 0x40 or the pause stack.
  void OnWorldTick(int64_t now, bool enabled, bool paused, Scene scene) {
    last_world_tick_ = now;
    have_world_tick_ = true;
    if (paused_latched_ && !paused) {
      unpaused_at_ = now;
    }
    paused_latched_ = paused;
    if (!enabled) {
      Reset(now);
      return;
    }
    ExpireTimeouts(now);
    const bool in_cutscene = scene == Scene::kCutscene;
    if (state_ == SkipState::kClosingMenu && !paused) {
      Set(SkipState::kSkipPending, now, "pause menu closed");
    } else if (state_ == SkipState::kSkipPending && !in_cutscene) {
      Set(SkipState::kIdle, now, "cutscene ended before the skip");
    } else if (state_ == SkipState::kSkipPending && direct_ && paused) {
      // START skips only where the game opens no pause menu; where it now does, Y is the way.
      direct_ = false;
      Set(SkipState::kIdle, now, "the game paused on START after all");
    }
    if (start_watch_) {
      if (paused || !in_cutscene) {
        start_watch_ = false;
      } else if (++ticks_since_start_ >= kPauseRefusedTicks &&
                 now - start_pressed_at_ >= kPauseRefusedMs) {
        start_watch_ = false;
        pause_refused_ = true;
        hint_until_ = now + kHintMs;
        transition_ = "START opened no pause menu, START skips this cutscene";
      }
    }
  }

  // After each poll of the active pad (runs in every loop, modal menus included).
  PollResult OnPadPoll(int64_t now, const PollInputs& in) {
    const uint16_t pressed = in.buttons & ~last_buttons_;
    last_buttons_ = in.buttons;
    ++polls_in_state_;
    PollResult out;
    if (!in.enabled) {
      Reset(now);
      return out;
    }
    ExpireTimeouts(now);
    UpdateChain(now, in);
    if (in.movie_playing) {
      return out;  // PlayMovie handles its own skip
    }
    const bool in_cutscene = in.scene == Scene::kCutscene;
    if (in_cutscene != in_cutscene_ || (in_cutscene && in.handle != handle_)) {
      // A new cutscene (or none): nothing of the last one carries over.
      in_cutscene_ = in_cutscene;
      handle_ = in.handle;
      skipped_this_cutscene_ = false;
      start_pressed_at_ = kNever;
      start_watch_ = false;
      pause_refused_ = false;
      hint_until_ = in_cutscene ? now + kHintMs : 0;
      close_menu_polls_ = 0;  // never carry a B press into gameplay or the next cutscene
      if (state_ != SkipState::kIdle) {
        Set(SkipState::kIdle, now, in_cutscene ? "next cutscene" : "cutscene ended");
      }
      direct_ = false;
      fast_ = false;
    }
    if (!in_cutscene) {
      return out;
    }

    // A chain, or auto-skip: skip without input, and without a prompt.
    if ((chain_ || in.auto_skip) && state_ == SkipState::kIdle && !skipped_this_cutscene_) {
      fast_ = true;
      direct_ = false;
      Set(SkipState::kSkipPending, now, chain_ ? "chained cutscene" : "auto-skip");
      return out;
    }

    const bool paused = Paused(now);
    if (paused) {
      start_watch_ = false;  // the game paused (a modal menu): START was not refused
    }
    if (pressed & kButtonStart) {
      // Pressed while paused: it closes the menu. Retail-skippable cutscenes skip on it already.
      const bool watch = !paused && !Paused(now, now) && state_ == SkipState::kIdle &&
                         !in.retail_skippable && now - unpaused_at_ >= kAfterUnpauseMs;
      start_pressed_at_ = now;
      if (watch && pause_refused_) {
        direct_ = true;
        fast_ = false;
        Set(SkipState::kSkipPending, now, "START where the game opens no pause menu");
      } else if (watch) {
        start_watch_ = true;
        ticks_since_start_ = 0;
      }
    }

    if (close_menu_polls_ > 0) {
      --close_menu_polls_;
      out.inject = kButtonB;
    } else if (paused && state_ == SkipState::kIdle && (pressed & kButtonY)) {
      close_menu_polls_ = kCloseMenuPolls;
      Set(SkipState::kClosingMenu, now, "Y in the pause menu");
    }

    // (A chain or auto-skip never gets here with a cutscene it has not tried: no hint for those.)
    const bool hints = state_ == SkipState::kIdle && !skipped_this_cutscene_;
    if (hints && (pressed & kButtonsAny)) {
      hint_until_ = now + kHintMs;
    }
    if (hints && Paused(now)) {
      out.show_prompt = true;
      out.prompt = Prompt::kYInPause;
      out.prompt_until_ms = now + kPausePromptMs;
    } else if (hints && now < hint_until_) {
      out.show_prompt = true;
      out.prompt =
          in.retail_skippable || pause_refused_ ? Prompt::kStartSkips : Prompt::kPauseThenY;
      out.prompt_until_ms = hint_until_;
    }
    return out;
  }

  // CinematicSkip's skippable gate and skip trigger: forced open only for a skip the player asked
  // for (Y, or START where the game opens no pause menu), a chain or auto-skip, and only while the
  // running cinematic is a cutscene by Classify, checked again as CinematicSkip runs.
  bool ForceSkip(bool enabled, Scene scene_now) const {
    return enabled && state_ == SkipState::kSkipPending && scene_now == Scene::kCutscene;
  }

  // CinematicSkip's 1.5 s minimum: waived for chained and auto skips, so each cutscene of a chain
  // does not play 1.5 s before it skips. The player's own skips keep it.
  bool WaiveMinimum(bool enabled, Scene scene_now) const {
    return ForceSkip(enabled, scene_now) && fast_;
  }

  // A QTE is never skipped, by us or by the retail START skip.
  static bool BlockSkip(bool enabled, Scene scene_now) {
    return enabled && scene_now == Scene::kQte;
  }

  // CinematicSkip passed every gate and starts the fast-forward (ours or the retail START skip).
  // Every cutscene that follows before the player has control again is skipped too.
  void OnSkipStarted(int64_t now) {
    skipped_this_cutscene_ = true;
    hint_until_ = 0;
    direct_ = false;
    fast_ = false;
    const bool armed = !chain_;
    chain_ = true;
    chain_quiet_since_ = kNever;
    control_since_ = kNever;
    if (state_ != SkipState::kIdle) {
      Set(SkipState::kIdle, now, armed ? "skip started, chain armed" : "skip started");
    } else if (armed) {
      transition_ = "skip started, chain armed";
    }
  }

  // A map load ends the chain: the next level's opening is not part of this scene.
  void OnMapLoad() {
    if (chain_) {
      chain_ = false;
      transition_ = "chain ended: a map load";
    }
  }

  SkipState state() const { return state_; }
  // Who asked for the skip that starts now, for the log.
  const char* SkipKind() const {
    if (state_ != SkipState::kSkipPending) {
      return "retail START";
    }
    return fast_ ? (chain_ ? "chain" : "auto") : direct_ ? "START, no pause menu" : "Y";
  }
  bool chain() const { return chain_; }
  bool pause_refused() const { return pause_refused_; }

  // The reason for the last state change, once; nullptr when nothing changed since the last call.
  const char* TakeTransition() {
    const char* why = transition_;
    transition_ = nullptr;
    return why;
  }

 private:
  static constexpr int64_t kNever = INT64_MIN / 2;

  bool Paused(int64_t now) const { return Paused(now, start_pressed_at_); }
  bool Paused(int64_t now, int64_t start_at) const {
    if (paused_latched_) {
      return true;
    }
    // A modal pause menu loop: the world tick stopped right after the player pressed START.
    return have_world_tick_ && now - last_world_tick_ >= kModalPauseGapMs &&
           start_at >= last_world_tick_ - kStartBeforeGapMs;
  }

  void UpdateChain(int64_t now, const PollInputs& in) {
    if (!chain_) {
      return;
    }
    const char* end = nullptr;
    if (in.movie_playing) {
      end = "chain ended: a movie";
    } else if (in.scene == Scene::kQte) {
      end = "chain ended: a QTE";
    } else if (in.scene == Scene::kCutscene) {
      chain_quiet_since_ = kNever;
      control_since_ = kNever;
    } else {
      if (chain_quiet_since_ == kNever) {
        chain_quiet_since_ = now;
      }
      if (!in.player_control) {
        control_since_ = kNever;
      } else if (control_since_ == kNever) {
        control_since_ = now;
      }
      if (control_since_ != kNever && now - control_since_ >= kChainControlMs) {
        end = "chain ended: the player has control";
      } else if (paused_latched_) {
        end = "chain ended: the game paused outside a cutscene";
      } else if (now - chain_quiet_since_ >= kChainGapMs) {
        end = "chain ended: no cutscene followed";
      }
    }
    if (end) {
      chain_ = false;
      transition_ = end;
    }
  }

  // Timeouts come first, in both hooks, so a stale request can never fire later.
  void ExpireTimeouts(int64_t now) {
    if (state_ == SkipState::kClosingMenu && now - state_since_ > kCloseMenuTimeoutMs &&
        polls_in_state_ > kCloseMenuTimeoutPolls) {
      close_menu_polls_ = 0;
      Set(SkipState::kIdle, now, "pause menu did not close, gave up");
    } else if (state_ == SkipState::kSkipPending && now - state_since_ > kSkipPendingTimeoutMs &&
               polls_in_state_ > kSkipPendingTimeoutPolls) {
      if (fast_) {
        skipped_this_cutscene_ = true;  // a chain or auto-skip tries each cutscene once
      }
      direct_ = false;
      fast_ = false;
      Set(SkipState::kIdle, now, "skip did not start, gave up");
    }
  }

  void Reset(int64_t now) {
    close_menu_polls_ = 0;
    hint_until_ = 0;
    in_cutscene_ = false;
    handle_ = 0;
    skipped_this_cutscene_ = false;
    start_pressed_at_ = kNever;
    start_watch_ = false;
    pause_refused_ = false;
    direct_ = false;
    fast_ = false;
    chain_ = false;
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
  uint64_t handle_ = 0;
  bool skipped_this_cutscene_ = false;
  int64_t start_pressed_at_ = kNever;
  int64_t unpaused_at_ = kNever;  // the world tick saw the game unpause
  int64_t hint_until_ = 0;
  // START with no pause menu (item 4): watching the press, and the verdict for this cutscene.
  bool start_watch_ = false;
  int ticks_since_start_ = 0;
  bool pause_refused_ = false;
  bool direct_ = false;  // the pending skip came from START where the game opens no pause menu
  bool fast_ = false;    // the pending skip is a chain or auto-skip (minimum waived)
  // One skip skips the chain: armed by a skip, ended by control, a QTE, a movie, a pause or a gap.
  bool chain_ = false;
  int64_t chain_quiet_since_ = kNever;
  int64_t control_since_ = kNever;
};

}  // namespace eatlead::cutscenes
