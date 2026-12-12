// Tests for port/src/eatlead_game_options_logic.h (the game's own options in PC Settings): the
// profile indices, the value checks, the one-time carry-over from the profile with the invert
// migration, and the Options intercept (the game's Options opens PC Settings instead). Header only,
// no SDK.
// port/tests/run_unit_tests.sh builds and runs it.

#include "eatlead_game_options_logic.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

using namespace eatlead::game_options;

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what.c_str());
    ++g_failures;
  }
}

bool Near(double a, double b) {
  return std::fabs(a - b) < 1e-6;
}

constexpr size_t kCount = static_cast<size_t>(Option::kCount);

// The game's defaults, in profile order.
std::array<float, kProfileOptionCount> Defaults() {
  return {1.0f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.0f, 0.0f, 1.0f, 0.40f};
}

void TestIndices() {
  // Invert, Aim Speed, the four volumes and Gamma; never the difficulty (6), the unused
  // sensitivity (7) or the debug HUD switch (8).
  const uint32_t ours[] = {0, 1, 2, 3, 4, 5, 9};
  for (uint32_t index : ours) {
    Check(OptionForIndex(index).has_value(), "index " + std::to_string(index) + " is ours");
  }
  for (uint32_t index : {6u, 7u, 8u, 10u, 0xFFFFu}) {
    Check(!OptionForIndex(index).has_value(), "index " + std::to_string(index) + " is not ours");
  }
  Check(OptionForIndex(9) == Option::kGamma && OptionForIndex(1) == Option::kAimSpeed &&
            OptionForIndex(3) == Option::kMusic,
        "indices map to the right options");
  for (size_t i = 0; i < kCount; ++i) {
    Check(static_cast<size_t>(kOptions[i].option) == i, "kOptions is in option order");
  }
}

void TestSanitize() {
  Check(Near(Sanitize(Option::kAimSpeed, 0.1), 0.25) && Near(Sanitize(Option::kAimSpeed, 9.0), 1.25),
        "aim speed clamps to the game's slider (0.25-1.25)");
  Check(Near(Sanitize(Option::kMusic, -1.0), 0.0) && Near(Sanitize(Option::kMusic, 1.5), 1.0),
        "volumes clamp to 0-1");
  Check(Near(Sanitize(Option::kGamma, std::numeric_limits<double>::quiet_NaN()), 0.40),
        "NaN gamma is the game's default");
  Check(Near(Sanitize(Option::kEffects, std::numeric_limits<double>::infinity()), 0.75),
        "infinite volume is the game's default");
  Check(Near(Sanitize(Option::kVoice, 0.35), 0.35), "a value in range is kept");
  Check(InvertToProfile(true) == -1.0 && InvertToProfile(false) == 1.0, "invert as the game stores it");
  Check(InvertFromProfile(-1.0f) && !InvertFromProfile(1.0f) && !InvertFromProfile(0.0f) &&
            !InvertFromProfile(std::numeric_limits<float>::quiet_NaN()),
        "the game inverts on a negative value only");
}

void TestCarryOver() {
  // A profile at the defaults, mouse not inverted: the defaults.
  Carried c = CarryOver(Defaults(), false);
  Check(!c.invert, "defaults: not inverted");
  Check(Near(c.values[static_cast<size_t>(Option::kAimSpeed)], 0.75) &&
            Near(c.values[static_cast<size_t>(Option::kGamma)], 0.40),
        "defaults: aim speed and gamma");

  // The player's own values come across, as floats from the profile.
  auto profile = Defaults();
  profile[1] = 0.85f;
  profile[3] = 0.55f;
  profile[9] = 0.6f;
  c = CarryOver(profile, false);
  Check(std::fabs(c.values[static_cast<size_t>(Option::kAimSpeed)] - 0.85) < 1e-6 + 1e-7 &&
            std::fabs(c.values[static_cast<size_t>(Option::kMusic)] - 0.55) < 1e-6 &&
            std::fabs(c.values[static_cast<size_t>(Option::kGamma)] - 0.6) < 1e-6,
        "the profile's values are carried");

  // The difficulty and the debug fields never leak into ours.
  profile = Defaults();
  profile[6] = 2.0f;
  profile[8] = 0.0f;
  c = CarryOver(profile, false);
  Check(Near(c.values[static_cast<size_t>(Option::kInterface)], 0.75), "fields 6-8 are ignored");

  // A damaged profile value is replaced by a sane one.
  profile = Defaults();
  profile[2] = std::numeric_limits<float>::quiet_NaN();
  profile[1] = 40.0f;
  c = CarryOver(profile, false);
  Check(Near(c.values[static_cast<size_t>(Option::kEffects)], 0.75) &&
            Near(c.values[static_cast<size_t>(Option::kAimSpeed)], 1.25),
        "a damaged profile value is made sane");

  // The invert migration: one row for the controller (profile) and the mouse (eatlead_kbm.invert_y).
  profile = Defaults();
  Check(!CarryOver(profile, false).invert, "invert: neither on -> off");
  Check(CarryOver(profile, true).invert, "invert: only the mouse on -> on");
  profile[0] = -1.0f;
  Check(CarryOver(profile, false).invert, "invert: only the controller on -> on");
  Check(CarryOver(profile, true).invert, "invert: both on -> on");
}

void TestCarryWhich() {
  std::array<bool, kCount> set{};
  auto carry = CarryWhich(set);
  bool all = true;
  for (bool b : carry) all = all && b;
  Check(all, "nothing set by the player: everything is carried");
  set[static_cast<size_t>(Option::kMusic)] = true;
  set[static_cast<size_t>(Option::kInvert)] = true;
  carry = CarryWhich(set);
  Check(!carry[static_cast<size_t>(Option::kMusic)] && !carry[static_cast<size_t>(Option::kInvert)],
        "a value the player set is kept");
  Check(carry[static_cast<size_t>(Option::kEffects)] && carry[static_cast<size_t>(Option::kGamma)],
        "the others are still carried");
}

void TestChanged() {
  Check(Changed(0.75, 0.8) && !Changed(0.75, 0.75) && !Changed(0.75, 0.7500000001),
        "changes of a slider step count, rounding does not");
  Check(Changed(0.75, std::numeric_limits<double>::quiet_NaN()), "never applied (NaN) is a change");
}

// The Options intercept: the game's Options dialog opens PC Settings instead, and nothing else does.
// The texts are as the game's own printer writes a ShowDialog op.
void TestIntercept() {
  const char* kOptions = "<Initiator>.Show( DG_Options )";
  Check(ShowsGameOptions(kOptions), "the game's Options show is DG_Options");
  Check(ShowsGameOptions("DG_Options"), "the name alone, at the end of the text");
  Check(ShowsGameOptions("ShowDialog(DG_Options, 0)"), "followed by a comma");
  Check(!ShowsGameOptions("<Initiator>.Show( DG_OptionsAudio )"), "a longer name is another dialog");
  Check(!ShowsGameOptions("<Initiator>.Show( DG_Options_Proxy )"), "so is one with an underscore");
  Check(!ShowsGameOptions("<Initiator>.Show( DG_ControllerLayout )"), "Controller Layout is not Options");
  Check(!ShowsGameOptions("<Initiator>.Show( DG_YesNo )") && !ShowsGameOptions(""), "nor DG_YesNo, nor no text");
  Check(ShowsGameOptions("<Initiator>.Show( DG_OptionsX ) DG_Options "), "a second mention that is the name");

  // The core promise: with PC Settings holding the options (the default), the game's live Options
  // screen never shows from the main menu's or the pause menu's Options row.
  Check(DecideShow(false, kOptions, true) == ShowAction::kOpenInstead,
        "the game's Options opens PC Settings instead (the op is consumed)");
  // The player's own choice of the game's screen gives it back.
  Check(DecideShow(false, kOptions, false) == ShowAction::kLetThrough,
        "with the game's own Options screen chosen, it shows");
  // The PC Settings row inside the game's Options (its op also names DG_Options) opens the panel.
  Check(DecideShow(true, kOptions, false) == ShowAction::kOpenFromRow &&
            DecideShow(true, kOptions, true) == ShowAction::kOpenFromRow &&
            DecideShow(true, "", true) == ShowAction::kOpenFromRow,
        "the PC Settings row opens the panel");
  // Every other dialog is the game's.
  for (const char* other : {"<Initiator>.Show( DG_YesNo )", "<Initiator>.Show( DG_Difficulty )",
                            "<Initiator>.Show( DG_ControllerLayout )", ""}) {
    Check(DecideShow(false, other, true) == ShowAction::kLetThrough,
          std::string("let through: '") + other + "'");
  }
}

}  // namespace

int main() {
  TestIndices();
  TestSanitize();
  TestCarryOver();
  TestCarryWhich();
  TestChanged();
  TestIntercept();
  if (g_failures == 0) {
    std::printf("game_options_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
