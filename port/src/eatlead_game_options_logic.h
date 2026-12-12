// eatlead - the game's own options (Invert Aim Pitch, Aim Speed, the four volumes, Gamma) kept in
// the port's config instead of the save's profile: which profile values they are, their ranges,
// the one-time carry-over from the profile, and which dialog shows open PC Settings instead of the
// game's Options. No SDK, so port/tests/game_options_logic_test.cpp runs it. The game side is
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

// --- The Options intercept ---------------------------------------------------------------------
//
// The main menu's and the pause menu's Options rows show the game's Options dialog (DG_Options)
// with a ShowDialog op. The dialog-op listener (eatlead_settings_menu.cpp, OnOptionsRow) consumes
// that op and opens PC Settings instead, so the game's live Options screen never shows, and nothing
// on it can make the game save its profile. Only the player's own choice of the game's screen
// (eatlead_game.use_game_options_screen) lets it through. The game's Controller Layout screen is
// reached only from DG_Options, so it is not reachable either (a pad layout page of our own comes
// later).

// Whether a ShowDialog op's text (its ToString) shows DG_Options, by that name and no longer one
// (DG_OptionsSomething is another dialog).
inline bool ShowsGameOptions(std::string_view op_text) {
  constexpr std::string_view kName = "DG_Options";
  for (size_t at = op_text.find(kName); at != std::string_view::npos; at = op_text.find(kName, at + 1)) {
    const size_t end = at + kName.size();
    const char next = end < op_text.size() ? op_text[end] : ' ';
    const bool word = (next >= 'A' && next <= 'Z') || (next >= 'a' && next <= 'z') ||
                      (next >= '0' && next <= '9') || next == '_';
    if (!word) {
      return true;
    }
  }
  return false;
}

// What the listener does with a ShowDialog op.
enum class ShowAction : uint8_t {
  kLetThrough,      // not ours: the game shows it
  kOpenFromRow,     // the "PC Settings" row in the game's own Options: open the panel, consume the op
  kOpenInstead,     // the game's Options: open PC Settings in its place, consume the op
};
// `pc_settings_row`: the op is the PC Settings row's own. `op_text`: the op's text.
// `active`: the port's settings hold the game's options (use_game_options_screen is off).
inline ShowAction DecideShow(bool pc_settings_row, std::string_view op_text, bool active) {
  if (pc_settings_row) {
    return ShowAction::kOpenFromRow;
  }
  if (active && ShowsGameOptions(op_text)) {
    return ShowAction::kOpenInstead;
  }
  return ShowAction::kLetThrough;
}

}  // namespace eatlead::game_options
