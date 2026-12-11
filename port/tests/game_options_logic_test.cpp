// Tests for port/src/eatlead_game_options_logic.h (the game's own options in PC Settings): the
// profile indices, the value checks, the one-time carry-over from the profile with the invert
// migration, and the walk to the game's Controller Layout screen. Header only, no SDK.
// port/tests/run_unit_tests.sh builds and runs it.

#include "eatlead_game_options_logic.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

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

// The walk, against a game that shows Options and then the layout screen.
struct Walk {
  LayoutWalk w;
  int64_t now = 0;
  std::vector<uint16_t> presses;
  void Frames(int count, bool released = true) {
    for (int i = 0; i < count; ++i) {
      now += 16;
      if (const uint16_t press = w.Tick(now, released)) presses.push_back(press);
    }
  }
  int Count(uint16_t button) const {
    int n = 0;
    for (uint16_t p : presses) n += p == button;
    return n;
  }
};

void TestLayoutWalk() {
  {
    Walk t;
    t.w.Start(t.now);
    Check(t.w.Running() && !t.w.WantsOptions(), "starts waiting for the player's buttons");
    t.Frames(5, false);
    Check(t.presses.empty(), "nothing pressed while the player still holds a button");
    t.Frames(1);
    Check(t.presses.size() == 1 && t.presses[0] == LayoutWalk::kButtonA, "A on the menu's Options row");
    Check(t.w.WantsOptions(), "and the Options dialog is let through");
    t.Frames(30);
    Check(t.presses.size() == 1, "nothing more until Options shows");
    t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now);
    Check(!t.w.WantsOptions(), "Options shown: no more let through");
    t.Frames(10);
    Check(t.presses.size() == 1, "it settles before the first Down");
    t.Frames(200);
    // Controller Layout is the eighth row of the game's Options (DG_Options), the cursor starts on
    // the first: seven Downs, whatever the constant says.
    Check(t.Count(LayoutWalk::kButtonDown) == 7, "seven Downs");
    Check(t.presses.back() == LayoutWalk::kButtonA && t.Count(LayoutWalk::kButtonA) == 2,
          "then A on Controller Layout");
    t.w.OnShow(LayoutWalk::Dialog::kLayout, t.now);
    Check(t.w.Guarding(), "the layout screen shows: the guard is on");
    Check(std::string(t.w.TakeLog() ? "x" : "") == "x", "and says so");
    t.Frames(100);
    Check(t.Count(LayoutWalk::kButtonA) == 2, "nothing pressed after it");
  }
  {
    // Presses are spaced: the game reads one press per poll pair.
    Walk t;
    t.w.Start(t.now);
    t.Frames(1);
    t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now);
    int64_t last = -1000;
    bool spaced = true;
    for (int i = 0; i < 400; ++i) {
      t.now += 16;
      if (t.w.Tick(t.now, true)) {
        spaced = spaced && t.now - last >= LayoutWalk::kPressGapMs;
        last = t.now;
      }
    }
    Check(spaced, "presses at least kPressGapMs apart");
  }
  {
    // No Options: gives up, nothing more pressed.
    Walk t;
    t.w.Start(t.now);
    t.Frames(1);
    t.Frames(400);
    Check(!t.w.Running() && t.presses.size() == 1, "no Options in 5 s: gives up after the one A");
    Check(!t.w.WantsOptions(), "and stops letting Options through");
  }
  {
    // Another dialog instead (a storage prompt): gives up.
    Walk t;
    t.w.Start(t.now);
    t.Frames(1);
    t.w.OnShow(LayoutWalk::Dialog::kOther, t.now);
    t.Frames(100);
    Check(!t.w.Running() && t.presses.size() == 1, "another dialog: gives up");
  }
  {
    // The player presses during the Downs: they take over.
    Walk t;
    t.w.Start(t.now);
    t.Frames(1);
    t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now);
    t.Frames(40);
    const size_t before = t.presses.size();
    t.w.OnPlayerInput(LayoutWalk::kButtonA, t.now);
    t.Frames(200);
    Check(!t.w.Running() && t.presses.size() == before, "the player's press stops the walk");
  }
  {
    // A button held for good: gives up without pressing anything.
    Walk t;
    t.w.Start(t.now);
    t.Frames(400, false);
    Check(!t.w.Running() && t.presses.empty(), "a button held 5 s: gives up, nothing pressed");
  }
  {
    // The player's input while still waiting for the release does not stop it (that is the press
    // that chose the row).
    Walk t;
    t.w.Start(t.now);
    t.w.OnPlayerInput(LayoutWalk::kButtonA, t.now);
    Check(t.w.Running(), "the choosing press does not stop it");
  }
}

// To the layout screen, as TestLayoutWalk: the guard is on.
Walk ToLayout() {
  Walk t;
  t.w.Start(t.now);
  t.Frames(1);
  t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now);
  t.Frames(200);
  t.w.OnShow(LayoutWalk::Dialog::kLayout, t.now);
  t.w.TakeLog();
  return t;
}

// Review R1: back from the layout screen, the game's live DG_Options must not be usable: a change
// there, then YES, would make the game save its profile.
void TestLayoutGuard() {
  constexpr uint16_t kAll = 0xFFFF;
  constexpr uint16_t kLeft = 0x0004;
  {
    Walk t = ToLayout();
    const size_t presses = t.presses.size();
    Check(t.w.Allowed() == (LayoutWalk::kButtonB | LayoutWalk::kButtonBack | LayoutWalk::kButtonStart),
          "on the layout screen only B, BACK and START reach the game");
    // The proxy shows first, then the real screen: no change.
    t.w.OnShow(LayoutWalk::Dialog::kLayout, t.now);
    Check(t.w.Guarding() && t.w.TakeLog() == nullptr, "the real layout screen after its proxy: still on");
    // A Hide op with no leave press before it (the proxy's): nothing moves on.
    t.Frames(10);
    t.w.OnHide(t.now);
    Check(t.w.GetStep() == LayoutStep::kOnLayout, "a Hide with no press before it: still on the layout");
    // A press the guard takes away is no leave press.
    t.w.OnPlayerInput(LayoutWalk::kButtonA, t.now);
    t.w.OnHide(t.now);
    Check(t.w.GetStep() == LayoutStep::kOnLayout, "A (taken away) then a Hide: still on the layout");
    // B, and the game hides the layout screen: DG_Options is back, B alone reaches it.
    t.Frames(30);
    t.w.OnPlayerInput(LayoutWalk::kButtonB, t.now);
    t.Frames(2);
    t.w.OnHide(t.now);
    Check(t.w.GetStep() == LayoutStep::kOnOptions && t.w.Allowed() == LayoutWalk::kButtonB,
          "B, Hide: on the game's Options only B reaches the game");
    Check(!(t.w.Allowed() & kLeft) && !(t.w.Allowed() & LayoutWalk::kButtonA) &&
              !(t.w.Allowed() & LayoutWalk::kButtonStart),
          "no slider or row there can be changed (Left, A, START taken away)");
    // The same B's Hide seen twice does not close two screens: the next needs its own press.
    t.w.OnHide(t.now);
    Check(t.w.GetStep() == LayoutStep::kOnOptions, "one press closes one screen");
    // Left, then a Hide: not a leave press.
    t.Frames(30);
    t.w.OnPlayerInput(kLeft, t.now);
    t.w.OnHide(t.now);
    Check(t.w.GetStep() == LayoutStep::kOnOptions, "Left then a Hide: still on the game's Options");
    // B again, the Options close: back on the menu, every button is the player's again.
    t.Frames(30);
    t.w.OnPlayerInput(LayoutWalk::kButtonB, t.now);
    t.Frames(1);
    t.w.OnHide(t.now);
    Check(!t.w.Running() && t.w.Allowed() == kAll, "B, Hide: back on the menu, the guard is off");
    Check(t.w.TakeLog() != nullptr, "and says so");
    t.Frames(100);
    Check(t.presses.size() == presses, "nothing was ever pressed for the player");
  }
  {
    // A Hide long after the press is not that press's.
    Walk t = ToLayout();
    t.w.OnPlayerInput(LayoutWalk::kButtonB, t.now);
    t.Frames(LayoutWalk::kHideAfterLeaveMs / 16 + 5);
    t.w.OnHide(t.now);
    Check(t.w.GetStep() == LayoutStep::kOnLayout, "a Hide over a second after B: still on the layout");
  }
  {
    // START and BACK leave the layout screen too (as the glyphs see it).
    Walk t = ToLayout();
    t.w.OnPlayerInput(LayoutWalk::kButtonStart, t.now);
    t.w.OnHide(t.now);
    Check(t.w.GetStep() == LayoutStep::kOnOptions, "START, Hide: the layout closed");
    // On DG_Options only B: START is taken away, so its Hide moves nothing on.
    t.Frames(30);
    t.w.OnPlayerInput(LayoutWalk::kButtonStart, t.now);
    t.w.OnHide(t.now);
    Check(t.w.GetStep() == LayoutStep::kOnOptions, "START on the game's Options is no leave press");
  }
  {
    // Another dialog shows (PC Settings again, a storage prompt): the guard is off at once.
    Walk t = ToLayout();
    t.w.OnShow(LayoutWalk::Dialog::kOther, t.now);
    Check(!t.w.Running() && t.w.Allowed() == kAll, "another dialog: guard off");
    Walk u = ToLayout();
    u.w.OnPlayerInput(LayoutWalk::kButtonB, u.now);
    u.w.OnHide(u.now);
    u.w.OnShow(LayoutWalk::Dialog::kOptions, u.now);
    Check(!u.w.Running() && u.w.Allowed() == kAll, "Options shown again (PC Settings opens): guard off");
  }
  {
    // A missed Hide never leaves the menus on B alone for long: one screen, at most a minute.
    Walk t = ToLayout();
    t.Frames(LayoutWalk::kGuardTimeoutMs / 16 - 10);
    Check(t.w.Guarding(), "the layout screen can be looked at for a while");
    t.Frames(20);
    Check(!t.w.Running() && t.w.Allowed() == kAll, "then the guard times out");
    Walk u = ToLayout();
    u.Frames(LayoutWalk::kGuardTimeoutMs / 16 - 10);
    u.w.OnPlayerInput(LayoutWalk::kButtonB, u.now);
    u.w.OnHide(u.now);
    u.Frames(20);
    Check(u.w.GetStep() == LayoutStep::kOnOptions, "the timeout starts again on the game's Options");
    u.Frames(LayoutWalk::kGuardTimeoutMs / 16 + 10);
    Check(!u.w.Running(), "and ends there too");
  }
  {
    // During the guard the player's presses never stop it (they are how it ends).
    Walk t = ToLayout();
    t.w.OnPlayerInput(LayoutWalk::kButtonA, t.now);
    Check(t.w.Guarding(), "a press during the guard does not stop it");
    // Not guarding: everything reaches the game.
    Walk u;
    Check(u.w.Allowed() == kAll, "no walk: every button");
    u.w.Start(u.now);
    Check(u.w.Allowed() == kAll, "during the walk itself: every button (a press stops it)");
  }
}

}  // namespace

int main() {
  TestIndices();
  TestSanitize();
  TestCarryOver();
  TestCarryWhich();
  TestChanged();
  TestLayoutWalk();
  TestLayoutGuard();
  if (g_failures == 0) {
    std::printf("game_options_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
