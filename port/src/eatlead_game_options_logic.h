// eatlead - the game's own options (Invert Aim Pitch, Aim Speed, the four volumes, Gamma) kept in
// the port's config instead of the save's profile: which profile values they are, their ranges,
// the one-time carry-over from the profile, and the presses that open the game's Controller Layout
// screen. No SDK, so port/tests/game_options_logic_test.cpp runs it. The game side is
// eatlead_game_options.cpp; see notes/options-merge.md.

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace eatlead::game_options {

// The options, by their index in the profile's GS_Profile_Options group (10 floats; 6 is the
// difficulty, 7 is unused, 8 is a debug switch: never ours).
enum class Option : uint8_t { kInvert, kAimSpeed, kEffects, kMusic, kVoice, kInterface, kGamma, kCount };

struct OptionInfo {
  Option option;
  uint32_t profile_index;
  std::string_view setting;  // eatlead_game.<name>
  double min, max, fallback;  // fallback: the game's default, for a value that is not a number
};

// Invert is stored by the game as 1.0 (normal) or -1.0 (inverted); the setting is a bool.
inline constexpr std::array<OptionInfo, static_cast<size_t>(Option::kCount)> kOptions = {{
    {Option::kInvert, 0, "eatlead_game.invert_aim", -1.0, 1.0, 1.0},
    {Option::kAimSpeed, 1, "eatlead_game.aim_speed", 0.25, 1.25, 0.75},
    {Option::kEffects, 2, "eatlead_game.effects_volume", 0.0, 1.0, 0.75},
    {Option::kMusic, 3, "eatlead_game.music_volume", 0.0, 1.0, 0.75},
    {Option::kVoice, 4, "eatlead_game.voice_volume", 0.0, 1.0, 0.75},
    {Option::kInterface, 5, "eatlead_game.interface_volume", 0.0, 1.0, 0.75},
    {Option::kGamma, 9, "eatlead_game.gamma", 0.0, 1.0, 0.40},
}};

constexpr uint32_t kProfileOptionCount = 10;

// The option a profile index holds, if it is one of ours.
inline std::optional<Option> OptionForIndex(uint32_t index) {
  for (const OptionInfo& info : kOptions) {
    if (info.profile_index == index) {
      return info.option;
    }
  }
  return std::nullopt;
}

inline const OptionInfo& Info(Option option) {
  return kOptions[static_cast<size_t>(option)];
}

// A value fit for the game: inside the option's range, the game's default when not a number. The
// read override returns only these, so a hand-edited config cannot feed the game something its
// sliders could never set.
inline double Sanitize(Option option, double value) {
  const OptionInfo& info = Info(option);
  if (!std::isfinite(value)) {
    return info.fallback;
  }
  return std::fmin(std::fmax(value, info.min), info.max);
}

// The profile float for Invert Aim Pitch.
inline double InvertToProfile(bool inverted) {
  return inverted ? -1.0 : 1.0;
}
// The game inverts when the value is negative (CalcPitch multiplies by it).
inline bool InvertFromProfile(double value) {
  return std::isfinite(value) && value < 0.0;
}

// The one-time carry-over, on the first start of a version with this feature: the player's values
// from the save's profile (already loaded), and the mouse's own old invert setting.
struct Carried {
  bool invert = false;
  // In option order, kAimSpeed to kGamma; [0] (invert) unused.
  std::array<double, static_cast<size_t>(Option::kCount)> values{};
};

// One row now inverts both the controller and the mouse, which used to be two settings (the game's
// Invert Aim Pitch, eatlead_kbm.invert_y). If either was on, both are: a player who inverted one of
// them most likely wants vertical aim inverted, and a wrong guess shows at the first look up and
// is one row to put back, while dropping an inversion they chose would not be.
inline Carried CarryOver(const std::array<float, kProfileOptionCount>& profile, bool mouse_inverted) {
  Carried carried;
  carried.invert = InvertFromProfile(profile[0]) || mouse_inverted;
  for (const OptionInfo& info : kOptions) {
    if (info.option != Option::kInvert) {
      carried.values[static_cast<size_t>(info.option)] =
          Sanitize(info.option, profile[info.profile_index]);
    }
  }
  return carried;
}

// Which options the carry-over writes: only those the player has not set themselves (in PC
// Settings, the config file or on the command line), so a choice made before the profile first
// loaded (a new player's first session creates the profile instead of loading it) is never
// replaced by the profile's value at a later start.
inline std::array<bool, static_cast<size_t>(Option::kCount)> CarryWhich(
    const std::array<bool, static_cast<size_t>(Option::kCount)>& set_by_player) {
  std::array<bool, static_cast<size_t>(Option::kCount)> carry{};
  for (size_t i = 0; i < carry.size(); ++i) {
    carry[i] = !set_by_player[i];
  }
  return carry;
}

// Whether two values differ enough to apply again (the sliders step by 0.05).
inline bool Changed(double a, double b) {
  return !(std::fabs(a - b) < 1e-6);
}

// --- Controller Layout -------------------------------------------------------------------------
//
// The game's Controller Layout screen (the 360 pad picture) is the eighth row of its Options
// dialog, which the port no longer shows. The PC Settings row "Controller layout" closes the panel
// and walks there with the game's own menus: the menu's Options row is still focused (opening PC
// Settings consumed its ShowDialog), so A, then once DG_Options shows, seven Downs and A. Anything
// unexpected ends the walk with nothing more pressed.
//
// Back out, the player passes the game's live DG_Options again (review R1): a change there would
// ask "accept these changes?", and YES makes the game save its profile (Profile1). So from the
// layout screen until that DG_Options has closed, a guard lets only B through the player's pad (no
// other button, no stick, no trigger): B closes the layout screen, and with nothing changed it
// closes DG_Options without asking. Nothing is ever pressed for the player.
//
// The guard fails safe (review 2): it has no timeout, and it ends only on positive evidence that
// the game's Options has closed:
// - The game's Hide ops do not name their dialog, but their text names whose: "<Initiator>.Hide("
//   is a dialog closing itself on the player's press; the layout's proxy is hidden 0.5 s later by
//   "<TempObject1>.Hide(", on its own. So a screen counts as closed on an Initiator Hide that
//   follows a B. Any other Hide moves nothing on, nor does a B the game ignored (a second B while
//   DG_Options is not taking input yet stays a press, but no Initiator Hide comes of it).
// - One press closes one screen: layout, then DG_Options, then the guard is off.
// - Another dialog shown over them (a storage prompt) is counted, and the next Initiator Hide is
//   its own; the guard stays on, with B alone.
// - The menus behind left for good: the title screen shows (B on the main menu), DG_Options shows
//   again (only from a menu's Options row), the game runs again (a walk from the pause menu), or a
//   map loads. Each means the game's Options is gone.
// When a signal is missed the player is on a screen that takes B alone until one of these.

enum class LayoutStep : uint8_t {
  kOff,
  kWaitRelease,  // the panel just closed: wait for the player's buttons to come up
  kWaitOptions,  // A pressed on the menu's Options row: wait for DG_Options to show
  kDowns,        // DG_Options is up: the Downs, one at a time
  kWaitLayout,   // A pressed on Controller Layout: wait for it to show
  kOnLayout,     // the layout screen is up: only B reaches the game
  kOnOptions,    // it closed, the let-through DG_Options is back: only B reaches the game
};

// What a Hide op's text says it hides: a dialog closing itself on the player's press
// ("<Initiator>.Hide("), or anything else (the layout proxy's "<TempObject1>.Hide(", run by the game
// on its own 0.5 s after the layout screen closes).
enum class HideKind : uint8_t { kInitiator, kOther };
inline HideKind ClassifyHide(std::string_view op_text) {
  return op_text.find("<Initiator>") != std::string_view::npos ? HideKind::kInitiator : HideKind::kOther;
}

class LayoutWalk {
 public:
  static constexpr uint16_t kButtonDown = 0x0002;
  static constexpr uint16_t kButtonStart = 0x0010;
  static constexpr uint16_t kButtonBack = 0x0020;
  static constexpr uint16_t kButtonA = 0x1000;
  static constexpr uint16_t kButtonB = 0x2000;
  static constexpr uint16_t kAll = 0xFFFF;
  static constexpr int kDowns = 7;
  static constexpr int64_t kSettleMs = 400;    // after a dialog shows, before the first press
  static constexpr int64_t kPressGapMs = 200;  // between presses (each is held for two polls)
  static constexpr int64_t kStepTimeoutMs = 5000;  // the walk's own steps only, never the guard

  // `from_pause`: the walk starts from the pause menu (the game is paused), so the game running
  // again means the pause menu, and the game's Options with it, has closed.
  void Start(int64_t now_ms, bool from_pause = false) {
    step_ = LayoutStep::kWaitRelease;
    since_ms_ = now_ms;
    downs_ = 0;
    b_pending_ = false;
    others_ = 0;
    from_pause_ = from_pause;
    log_ = "controller layout: walking there";
  }
  bool Running() const { return step_ != LayoutStep::kOff; }
  LayoutStep GetStep() const { return step_; }

  // The game showed a dialog. Returns true when it is the DG_Options the walk asked for, which must
  // reach the game (shown, not replaced by PC Settings): only then, once.
  enum class Dialog : uint8_t { kOptions, kLayout, kTitle, kOther };
  bool OnShow(Dialog dialog, int64_t now_ms) {
    if (step_ == LayoutStep::kWaitOptions && dialog == Dialog::kOptions) {
      step_ = LayoutStep::kDowns;
      since_ms_ = now_ms;
      next_press_ms_ = now_ms + kSettleMs;
      log_ = "the game's Options shows once, for Controller Layout";
      return true;
    }
    if (step_ == LayoutStep::kWaitLayout && dialog == Dialog::kLayout) {
      Enter(LayoutStep::kOnLayout, "controller layout: shown (only B reaches it)");
    } else if (Guarding()) {
      switch (dialog) {
        case Dialog::kLayout:
          // The layout screen shows through a proxy: the real one follows. (Shown again from
          // DG_Options cannot happen with B alone, and would be the layout screen again anyway.)
          if (step_ == LayoutStep::kOnOptions) {
            Enter(LayoutStep::kOnLayout, "controller layout: shown again (only B reaches it)");
          }
          break;
        case Dialog::kOptions:
          // DG_Options only shows from a menu's Options row: the player is back on the menu.
          Stop("controller layout: back on the menu (Options chosen again)");
          break;
        case Dialog::kTitle:
          Stop("controller layout: back on the title screen");
          break;
        case Dialog::kOther:
          // Over the guarded screen (a storage prompt): its own close is the next Initiator Hide.
          if (others_ < kMaxOthers) ++others_;
          log_ = "controller layout: another dialog over it; still only B";
          break;
      }
    } else if (step_ != LayoutStep::kOff && step_ != LayoutStep::kWaitRelease) {
      Stop("controller layout: gave up (another dialog showed)");
    }
    return false;
  }
  // The game ran a Hide op, of this kind (ClassifyHide).
  void OnHide(HideKind kind) {
    if (!Guarding() || kind != HideKind::kInitiator || !b_pending_) {
      return;
    }
    b_pending_ = false;  // one press closes one screen
    if (others_ > 0) {
      --others_;
      log_ = "controller layout: the dialog over it closed; still only B";
    } else if (step_ == LayoutStep::kOnLayout) {
      Enter(LayoutStep::kOnOptions, "controller layout: closed; only B reaches the game's Options");
    } else {
      Stop("controller layout: back on the menu (the game's Options closed)");
    }
  }
  // The player pressed something of their own (buttons: the new presses). During the walk they
  // take over; during the guard a B is noted for OnHide.
  void OnPlayerInput(uint16_t pressed, int64_t /*now_ms*/) {
    if (Guarding()) {
      if (pressed & kButtonB) {
        b_pending_ = true;
      }
    } else if (step_ != LayoutStep::kOff && step_ != LayoutStep::kWaitRelease) {
      Stop("controller layout: stopped (the player pressed something)");
    }
  }
  // The game is running (not paused) this frame.
  void OnGameRunning() {
    if (Guarding() && from_pause_) {
      Stop("controller layout: back in the game (the pause menu closed)");
    }
  }
  // A map starts loading: the menus are gone.
  void OnMapLoad() {
    if (Running()) {
      Stop(Guarding() ? "controller layout: guard ends (a map loads)" : "controller layout: gave up (a map loads)");
    }
  }
  // While the guard is on, only B of the player's buttons reaches the game (and no stick or
  // trigger); otherwise all of them.
  bool Guarding() const { return step_ == LayoutStep::kOnLayout || step_ == LayoutStep::kOnOptions; }
  uint16_t Allowed() const { return Guarding() ? kButtonB : kAll; }
  // Each game frame. The buttons to press now (0 for none). `released`: no player button held.
  uint16_t Tick(int64_t now_ms, bool released) {
    switch (step_) {
      case LayoutStep::kOff:
      case LayoutStep::kOnLayout:
      case LayoutStep::kOnOptions:
        return 0;  // the guard has no timeout (review 2, F2): it ends on evidence only
      case LayoutStep::kWaitRelease:
        if (!released) {
          if (TimedOut(now_ms)) {
            Stop("controller layout: gave up (a button stayed held)");
          }
          return 0;
        }
        step_ = LayoutStep::kWaitOptions;
        since_ms_ = now_ms;
        return kButtonA;
      case LayoutStep::kWaitOptions:
      case LayoutStep::kWaitLayout:
        if (TimedOut(now_ms)) {
          Stop(step_ == LayoutStep::kWaitOptions ? "controller layout: gave up (no Options)"
                                                 : "controller layout: gave up (no layout screen)");
        }
        return 0;
      case LayoutStep::kDowns:
        if (now_ms < next_press_ms_) {
          return 0;
        }
        next_press_ms_ = now_ms + kPressGapMs;
        if (downs_ < kDowns) {
          ++downs_;
          return kButtonDown;
        }
        step_ = LayoutStep::kWaitLayout;
        since_ms_ = now_ms;
        return kButtonA;
    }
    return 0;
  }
  // The last change, once (nullptr when none).
  const char* TakeLog() {
    const char* log = log_;
    log_ = nullptr;
    return log;
  }
  // Whether the walk is waiting for DG_Options to show.
  bool WantsOptions() const { return step_ == LayoutStep::kWaitOptions; }
  // Dialogs shown over the guarded screen and not yet closed.
  int Others() const { return others_; }

 private:
  static constexpr int kMaxOthers = 8;
  bool TimedOut(int64_t now_ms) const { return now_ms - since_ms_ > kStepTimeoutMs; }
  void Enter(LayoutStep step, const char* why) {
    step_ = step;
    b_pending_ = false;
    others_ = 0;
    log_ = why;
  }
  void Stop(const char* why) {
    step_ = LayoutStep::kOff;
    b_pending_ = false;
    others_ = 0;
    log_ = why;
  }

  LayoutStep step_ = LayoutStep::kOff;
  int64_t since_ms_ = 0;
  int64_t next_press_ms_ = 0;
  int downs_ = 0;
  bool b_pending_ = false;  // a B since the guard last moved on, not yet matched by a Hide
  int others_ = 0;
  bool from_pause_ = false;
  const char* log_ = nullptr;
};

}  // namespace eatlead::game_options
