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
// Settings consumed its ShowDialog), so A, then once DG_Options shows, seven Downs and A. B then
// backs out through the game's own screens. Anything unexpected ends the walk with nothing more
// pressed.

enum class LayoutStep : uint8_t {
  kOff,
  kWaitRelease,  // the panel just closed: wait for the player's buttons to come up
  kWaitOptions,  // A pressed on the menu's Options row: wait for DG_Options to show
  kDowns,        // DG_Options is up: the Downs, one at a time
  kWaitLayout,   // A pressed on Controller Layout: wait for it to show
};

class LayoutWalk {
 public:
  static constexpr uint16_t kButtonDown = 0x0002;
  static constexpr uint16_t kButtonA = 0x1000;
  static constexpr int kDowns = 7;
  static constexpr int64_t kSettleMs = 400;    // after a dialog shows, before the first press
  static constexpr int64_t kPressGapMs = 200;  // between presses (each is held for two polls)
  static constexpr int64_t kStepTimeoutMs = 5000;

  void Start(int64_t now_ms) {
    step_ = LayoutStep::kWaitRelease;
    since_ms_ = now_ms;
    downs_ = 0;
    log_ = "controller layout: walking there";
  }
  bool Running() const { return step_ != LayoutStep::kOff; }
  LayoutStep GetStep() const { return step_; }

  // The game showed a dialog: whether it is DG_Options, DG_ControllerLayout or something else.
  enum class Dialog : uint8_t { kOptions, kLayout, kOther };
  void OnShow(Dialog dialog, int64_t now_ms) {
    if (step_ == LayoutStep::kWaitOptions && dialog == Dialog::kOptions) {
      step_ = LayoutStep::kDowns;
      since_ms_ = now_ms;
      next_press_ms_ = now_ms + kSettleMs;
    } else if (step_ == LayoutStep::kWaitLayout && dialog == Dialog::kLayout) {
      Stop("controller layout: shown");
    } else if (step_ != LayoutStep::kOff && step_ != LayoutStep::kWaitRelease) {
      Stop("controller layout: gave up (another dialog showed)");
    }
  }
  // The player pressed something of their own: they take over.
  void OnPlayerInput() {
    if (step_ != LayoutStep::kOff && step_ != LayoutStep::kWaitRelease) {
      Stop("controller layout: stopped (the player pressed something)");
    }
  }
  // Each game frame. The buttons to press now (0 for none). `released`: no player button held.
  uint16_t Tick(int64_t now_ms, bool released) {
    switch (step_) {
      case LayoutStep::kOff:
        return 0;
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
  // Whether the walk is waiting for DG_Options to show: the Options op must reach the game.
  bool WantsOptions() const { return step_ == LayoutStep::kWaitOptions; }

 private:
  bool TimedOut(int64_t now_ms) const { return now_ms - since_ms_ > kStepTimeoutMs; }
  void Stop(const char* why) {
    step_ = LayoutStep::kOff;
    log_ = why;
  }

  LayoutStep step_ = LayoutStep::kOff;
  int64_t since_ms_ = 0;
  int64_t next_press_ms_ = 0;
  int downs_ = 0;
  const char* log_ = nullptr;
};

}  // namespace eatlead::game_options
