// Tests for port/src/eatlead_game_options_logic.h (the game's own options in PC Settings): the
// profile indices, the value checks, the one-time carry-over from the profile with the invert
// migration, the walk to the game's Controller Layout screen and the guard on the way back (review
// R1 and its second review: F1-F4). Header only, no SDK.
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
Walk ToLayout(bool from_pause = false) {
  Walk t;
  t.w.Start(t.now, from_pause);
  t.Frames(1);
  t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now);
  t.Frames(200);
  t.w.OnShow(LayoutWalk::Dialog::kLayout, t.now);
  t.w.TakeLog();
  return t;
}

// B, and the game closes the screen it is on with an Initiator Hide.
void CloseWithB(Walk& t) {
  t.w.OnPlayerInput(LayoutWalk::kButtonB, t.now);
  t.Frames(1);
  t.w.OnHide(HideKind::kInitiator);
}

// To the game's Options on the way back: the guard's second screen.
Walk ToOptions(bool from_pause = false) {
  Walk t = ToLayout(from_pause);
  CloseWithB(t);
  t.w.TakeLog();
  return t;
}

// Review R1: back from the layout screen, the game's live DG_Options must not be usable: a change
// there, then YES, would make the game save its profile. Review 2: the guard fails safe.
void TestLayoutGuard() {
  constexpr uint16_t kAll = 0xFFFF;
  constexpr uint16_t kLeft = 0x0004;
  constexpr uint16_t kUp = 0x0001;
  constexpr uint16_t kRightShoulder = 0x0200;
  {
    Walk t = ToLayout();
    const size_t presses = t.presses.size();
    Check(t.w.Allowed() == LayoutWalk::kButtonB, "on the layout screen only B reaches the game");
    // The proxy shows first, then the real screen: no change.
    t.w.OnShow(LayoutWalk::Dialog::kLayout, t.now);
    Check(t.w.GetStep() == LayoutStep::kOnLayout && t.w.TakeLog() == nullptr,
          "the real layout screen after its proxy: still on");
    // An Initiator Hide with no B before it: nothing moves on.
    t.Frames(10);
    t.w.OnHide(HideKind::kInitiator);
    Check(t.w.GetStep() == LayoutStep::kOnLayout, "a Hide with no B before it: still on the layout");
    // A press the guard takes away is no leave press: A, BACK, START, Left.
    for (uint16_t taken : {LayoutWalk::kButtonA, LayoutWalk::kButtonBack, LayoutWalk::kButtonStart, kLeft}) {
      t.w.OnPlayerInput(taken, t.now);
      t.w.OnHide(HideKind::kInitiator);
    }
    Check(t.w.GetStep() == LayoutStep::kOnLayout, "A, BACK, START, Left (taken away), then Hides: still on the layout");
    // B, then a Hide that is not a close (the proxy's TempObject Hide): nothing moves on.
    t.w.OnPlayerInput(LayoutWalk::kButtonB, t.now);
    t.w.OnHide(HideKind::kOther);
    Check(t.w.GetStep() == LayoutStep::kOnLayout, "B, then a Hide that is no close: still on the layout");
    // That B's own close: DG_Options is back, B alone reaches it.
    t.w.OnHide(HideKind::kInitiator);
    Check(t.w.GetStep() == LayoutStep::kOnOptions && t.w.Allowed() == LayoutWalk::kButtonB,
          "B, Initiator Hide: on the game's Options only B reaches the game");
    Check(!(t.w.Allowed() & (kLeft | kUp | LayoutWalk::kButtonA | LayoutWalk::kButtonStart |
                             LayoutWalk::kButtonBack | kRightShoulder)),
          "no slider or row there can be changed (Up, Left, A, START, BACK, RB taken away)");
    Check(t.w.TakeLog() != nullptr, "and says so");
    // The same B's Hide seen twice does not close two screens: the next needs its own press.
    t.w.OnHide(HideKind::kInitiator);
    Check(t.w.GetStep() == LayoutStep::kOnOptions, "one press closes one screen");
    // Left, then a Hide: not a leave press.
    t.Frames(30);
    t.w.OnPlayerInput(kLeft, t.now);
    t.w.OnHide(HideKind::kInitiator);
    Check(t.w.GetStep() == LayoutStep::kOnOptions, "Left then a Hide: still on the game's Options");
    // B again, the Options close: back on the menu, every button is the player's again.
    t.Frames(30);
    CloseWithB(t);
    Check(!t.w.Running() && t.w.Allowed() == kAll, "B, Hide: back on the menu, the guard is off");
    Check(t.w.TakeLog() != nullptr, "and says so");
    t.Frames(100);
    Check(t.presses.size() == presses, "nothing was ever pressed for the player");
  }
  {
    // A late Hide still counts: there is no time window to miss (a hitch between B and its Hide).
    Walk t = ToLayout();
    t.w.OnPlayerInput(LayoutWalk::kButtonB, t.now);
    t.Frames(500);
    t.w.OnHide(HideKind::kInitiator);
    Check(t.w.GetStep() == LayoutStep::kOnOptions, "a Hide 8 s after B: the layout closed");
  }
  {
    // F1: B, then B again 0.22 s later while DG_Options is not taking input yet (the game ignores
    // it), then the proxy's TempObject Hide 0.5 s after the layout closed. The guard stays on.
    Walk t = ToLayout();
    t.w.OnPlayerInput(LayoutWalk::kButtonB, t.now);
    t.w.OnHide(HideKind::kInitiator);  // the layout closes
    Check(t.w.GetStep() == LayoutStep::kOnOptions, "F1: the first B closes the layout");
    t.Frames(14);  // 0.22 s
    t.w.OnPlayerInput(LayoutWalk::kButtonB, t.now);  // ignored by the game: no Hide of its own
    t.Frames(18);  // 0.5 s after the layout closed
    t.w.OnHide(HideKind::kOther);  // <TempObject1>.Hide(
    Check(t.w.GetStep() == LayoutStep::kOnOptions && t.w.Allowed() == LayoutWalk::kButtonB,
          "F1: B, B 0.22 s later, the proxy's Hide: still only B on the game's Options");
    t.Frames(200);
    t.w.OnPlayerInput(kLeft, t.now);
    t.w.OnHide(HideKind::kOther);
    Check(t.w.Guarding() && t.w.Allowed() == LayoutWalk::kButtonB, "F1: and stays so");
    // The B that the game did take closes the Options; then the guard is off.
    CloseWithB(t);
    Check(!t.w.Running(), "F1: a B the game takes closes the Options: guard off");
  }
  {
    // F2: no timeout. Ten minutes on the layout screen, then ten on the game's Options: only B,
    // all along.
    Walk t = ToLayout();
    for (int minute = 0; minute < 10; ++minute) t.Frames(60000 / 16);
    Check(t.w.GetStep() == LayoutStep::kOnLayout && t.w.Allowed() == LayoutWalk::kButtonB,
          "F2: ten minutes on the layout screen: still only B");
    CloseWithB(t);
    for (int minute = 0; minute < 10; ++minute) t.Frames(60000 / 16);
    Check(t.w.GetStep() == LayoutStep::kOnOptions && t.w.Allowed() == LayoutWalk::kButtonB,
          "F2: ten minutes on the game's Options: still only B");
    Check(t.w.TakeLog() != nullptr, "F2: (the close was logged)");
    Check(t.w.TakeLog() == nullptr, "F2: and nothing since (no timeout)");
  }
  {
    // F3: another dialog over the guarded screen (a storage prompt). The guard stays on, with B
    // alone; that dialog's own close is not the Options closing.
    Walk t = ToOptions();
    t.w.OnShow(LayoutWalk::Dialog::kOther, t.now);
    Check(t.w.GetStep() == LayoutStep::kOnOptions && t.w.Allowed() == LayoutWalk::kButtonB && t.w.Others() == 1,
          "F3: another dialog over the game's Options: still only B");
    CloseWithB(t);  // closes the prompt
    Check(t.w.GetStep() == LayoutStep::kOnOptions && t.w.Others() == 0,
          "F3: its close: back on the game's Options, still only B");
    CloseWithB(t);  // closes the Options
    Check(!t.w.Running(), "F3: then B closes the Options: guard off");
    // Over the layout screen too, and two deep.
    Walk u = ToLayout();
    u.w.OnShow(LayoutWalk::Dialog::kOther, u.now);
    u.w.OnShow(LayoutWalk::Dialog::kOther, u.now);
    CloseWithB(u);
    CloseWithB(u);
    Check(u.w.GetStep() == LayoutStep::kOnLayout && u.w.Allowed() == LayoutWalk::kButtonB,
          "F3: two dialogs over the layout screen closed: still on the layout");
    CloseWithB(u);
    Check(u.w.GetStep() == LayoutStep::kOnOptions, "F3: then B closes the layout");
    // The B that closed the prompt is used up: a Hide with no new B does not close the Options.
    Walk w = ToOptions();
    w.w.OnShow(LayoutWalk::Dialog::kOther, w.now);
    CloseWithB(w);
    w.w.OnHide(HideKind::kInitiator);
    Check(w.w.GetStep() == LayoutStep::kOnOptions, "F3: the prompt's B closes the prompt only");
    // Many dialogs (more than it counts): still only B.
    Walk v = ToOptions();
    for (int i = 0; i < 20; ++i) v.w.OnShow(LayoutWalk::Dialog::kOther, v.now);
    Check(v.w.Guarding() && v.w.Allowed() == LayoutWalk::kButtonB, "F3: twenty dialogs over it: still only B");
  }
  {
    // The guard ends on evidence that the Options are gone.
    Walk t = ToOptions();
    t.w.OnShow(LayoutWalk::Dialog::kTitle, t.now);
    Check(!t.w.Running() && t.w.Allowed() == kAll, "the title screen shows (B on the main menu): guard off");
    Walk u = ToOptions();
    u.w.OnShow(LayoutWalk::Dialog::kOptions, u.now);
    Check(!u.w.Running() && u.w.Allowed() == kAll, "DG_Options shown again (from a menu's Options row): guard off");
    Walk v = ToLayout();
    v.w.OnMapLoad();
    Check(!v.w.Running() && v.w.Allowed() == kAll, "a map loads: guard off");
    // From the pause menu: the game running again means the pause menu closed.
    Walk p = ToOptions(true);
    p.w.OnGameRunning();
    Check(!p.w.Running() && p.w.Allowed() == kAll, "from the pause menu, the game runs again: guard off");
    // From the main menu (the front end runs, not paused) that is no evidence.
    Walk m = ToOptions(false);
    m.w.OnGameRunning();
    Check(m.w.GetStep() == LayoutStep::kOnOptions, "from the main menu, the game running: still on");
    Walk l = ToLayout(true);
    l.w.OnShow(LayoutWalk::Dialog::kOther, l.now);
    l.w.OnGameRunning();
    Check(!l.w.Running(), "from the pause menu, the game runs again over a prompt too: guard off");
  }
  {
    // The layout screen shown again from the game's Options: back to the layout step, and a B
    // pressed before it (that the game ignored) does not count for it.
    Walk t = ToOptions();
    t.w.OnPlayerInput(LayoutWalk::kButtonB, t.now);
    t.w.OnShow(LayoutWalk::Dialog::kLayout, t.now);
    Check(t.w.GetStep() == LayoutStep::kOnLayout && t.w.Allowed() == LayoutWalk::kButtonB,
          "the layout screen again: on the layout, only B");
    t.w.OnHide(HideKind::kInitiator);
    Check(t.w.GetStep() == LayoutStep::kOnLayout, "a B from before it does not close it");
    CloseWithB(t);
    Check(t.w.GetStep() == LayoutStep::kOnOptions, "its own B does");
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

// F4: the walk's DG_Options is let through once, only while the walk waits for it; nothing is left
// over once the walk has stopped, however it stopped.
void TestLetThrough() {
  {
    Walk t;
    Check(!t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now), "no walk: Options is not let through");
    t.w.Start(t.now);
    Check(!t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now), "waiting for the release: not yet");
    t.Frames(1);
    Check(t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now), "after the walk's A: let through");
    Check(!t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now), "once only");
  }
  {
    // The walk stops while it waits for DG_Options (another dialog shows): the next Options press
    // of the player's gets PC Settings, not the game's live screen.
    Walk t;
    t.w.Start(t.now);
    t.Frames(1);
    t.w.OnShow(LayoutWalk::Dialog::kOther, t.now);
    Check(!t.w.Running(), "F4: another dialog while waiting for Options: the walk stops");
    Check(!t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now), "F4: and the next Options is not let through");
  }
  {
    // The same after the walk's own timeout, a player press, and a map load.
    Walk t;
    t.w.Start(t.now);
    t.Frames(1);
    t.Frames(LayoutWalk::kStepTimeoutMs / 16 + 2);
    Check(!t.w.Running() && !t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now),
          "F4: after the walk timed out: not let through");
    Walk u;
    u.w.Start(u.now);
    u.Frames(1);
    u.w.OnMapLoad();
    Check(!u.w.Running() && !u.w.OnShow(LayoutWalk::Dialog::kOptions, u.now), "F4: after a map load: not let through");
  }
  {
    // On the way back, DG_Options shown is never let through (it is a new one, from the menu).
    Walk t = ToOptions();
    Check(!t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now), "the guard's Options shown again: not let through");
  }
}

// What the Hide ops' text says (the game's own printer).
void TestClassifyHide() {
  Check(ClassifyHide("<Initiator>.Hide( ") == HideKind::kInitiator, "<Initiator>.Hide( is a close");
  Check(ClassifyHide("<TempObject1>.Hide( ") == HideKind::kOther, "<TempObject1>.Hide( is not");
  Check(ClassifyHide("") == HideKind::kOther, "no text is not");
  Check(ClassifyHide("DG_Options.Hide( ") == HideKind::kOther, "a named dialog is not (never seen; fails safe)");
}

// The walk's timings at their edges, in milliseconds written out (not from the constants, so a
// changed constant or comparison fails here).
void TestWalkTimings() {
  {
    // Settle 400 ms after Options shows, then a Down every 200 ms.
    LayoutWalk w;
    w.Start(0);
    w.Tick(10, true);  // A
    w.OnShow(LayoutWalk::Dialog::kOptions, 1000);
    Check(w.Tick(1399, true) == 0, "no Down 399 ms after Options shows");
    Check(w.Tick(1400, true) == LayoutWalk::kButtonDown, "the first Down 400 ms after");
    Check(w.Tick(1599, true) == 0, "no Down 199 ms after the last");
    Check(w.Tick(1600, true) == LayoutWalk::kButtonDown, "the next 200 ms after");
  }
  {
    // The walk's own steps give up after 5 s, not before (the guard never does).
    LayoutWalk w;
    w.Start(0);
    w.Tick(100, true);  // A, waiting for Options since 100
    w.Tick(5100, true);
    Check(w.Running(), "waiting for Options exactly 5 s: still waiting");
    w.Tick(5101, true);
    Check(!w.Running(), "5 s and 1 ms: gives up");
    LayoutWalk h;
    h.Start(0);
    h.Tick(5000, false);
    Check(h.Running(), "a button held exactly 5 s: still waiting");
    h.Tick(5001, false);
    Check(!h.Running(), "5 s and 1 ms: gives up");
  }
  {
    // Waiting for the layout screen: the step timeout, and the player's press (they take over).
    Walk t;
    t.w.Start(t.now);
    t.Frames(1);
    t.w.OnShow(LayoutWalk::Dialog::kOptions, t.now);
    t.Frames(200);
    Check(t.w.GetStep() == LayoutStep::kWaitLayout, "(waiting for the layout screen)");
    Walk u = t;
    t.w.OnPlayerInput(LayoutWalk::kButtonB, t.now);
    Check(!t.w.Running() && t.w.Allowed() == 0xFFFF, "a press while waiting for the layout screen stops the walk");
    u.Frames(5000 / 16 + 2);
    Check(!u.w.Running(), "no layout screen in 5 s: gives up");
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
  TestLetThrough();
  TestClassifyHide();
  TestWalkTimings();
  if (g_failures == 0) {
    std::printf("game_options_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
