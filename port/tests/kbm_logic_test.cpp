// Tests for port/src/eatlead_kbm_logic.h. Header only, no SDK:
//   c++ -std=c++20 -I port/src port/tests/kbm_logic_test.cpp -o kbm_logic_test && ./kbm_logic_test

#include "eatlead_kbm_logic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace eatlead::kbm;

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  }
}

bool Near(double a, double b, double eps = 1e-4) {
  return std::fabs(a - b) < eps;
}

void TestDeviceSwitch() {
  DeviceSwitch s;
  Check(!s.IsKbm(Mode::kAuto), "auto starts on the pad");
  Check(s.IsKbm(Mode::kKbm), "kbm mode is always keyboard+mouse");
  Check(!s.IsKbm(Mode::kPad), "pad mode is never keyboard+mouse");

  s.OnKbmInput(1000);
  Check(s.IsKbm(Mode::kAuto), "a key switches to keyboard+mouse");
  Check(!s.IsKbm(Mode::kPad), "pad mode ignores keys");

  s.OnPadInput(1100);  // 100 ms after the key: inside the hysteresis
  Check(s.IsKbm(Mode::kAuto), "pad input right after a key does not switch back");
  s.OnPadInput(1300);  // 300 ms after the last key
  Check(!s.IsKbm(Mode::kAuto), "pad input 250 ms after the last key switches to the pad");

  s.OnKbmInput(1400);  // 100 ms after pad input
  Check(!s.IsKbm(Mode::kAuto), "a key right after pad input does not switch");
  s.OnKbmInput(1600);
  Check(s.IsKbm(Mode::kAuto), "a key 250 ms after the pad switches back");

  // notes/bugs.md "Intermittent: prompts suite run R": a single key inside the hysteresis after a
  // pad press used to be dropped, so the game stayed on the pad until the next key. It now switches
  // once the pad has been quiet for 250 ms.
  DeviceSwitch late;
  late.OnKbmInput(1000);
  late.OnPadInput(1300);  // the pad takes over
  late.OnKbmInput(1400);  // one key, 100 ms after the pad; then nothing
  late.Settle(1500);
  Check(!late.IsKbm(Mode::kAuto), "a key 100 ms after the pad waits out the hysteresis");
  late.Settle(1550);
  Check(late.IsKbm(Mode::kAuto), "and switches to the keyboard 250 ms after the pad went quiet");
  // The same the other way: one pad press just after a key.
  late.OnPadInput(1600);  // 200 ms after the last key (1400): held back
  late.Settle(1640);
  Check(late.IsKbm(Mode::kAuto), "a pad press 200 ms after a key waits out the hysteresis");
  late.Settle(1650);
  Check(!late.IsKbm(Mode::kAuto), "and switches to the pad 250 ms after the keys went quiet");
  // A device that keeps reporting keeps the game: a key tapped while the pad is held never switches.
  DeviceSwitch pad_held;
  pad_held.OnPadInput(0);
  for (int64_t t = 0; t <= 2000; t += 16) {
    pad_held.OnPadInput(t);
    if (t == 800) {
      pad_held.OnKbmInput(t + 1);
    }
    pad_held.Settle(t + 8);
  }
  Check(!pad_held.IsKbm(Mode::kAuto), "a key tapped while the pad is held does not take over");

  // Held keys keep reporting: a pad touched mid-strafe never takes over.
  DeviceSwitch held;
  for (int64_t t = 0; t <= 2000; t += 16) {
    held.OnKbmInput(t);
    if (t >= 500) {
      held.OnPadInput(t + 1);
    }
  }
  Check(held.IsKbm(Mode::kAuto), "a pad nudged while keys are held does not take over");
}

// No controller plugged in: keyboard and mouse own the game (and the prompts) from the first frame,
// before any key. A controller plugged in keeps the old start on the pad.
void TestPadPresence() {
  DeviceSwitch none;
  none.OnPadPresence(false, 0);
  none.Settle(0);
  Check(none.IsKbm(Mode::kAuto), "no controller: starts on keyboard and mouse");
  Check(!none.IsKbm(Mode::kPad), "no controller: pad mode still ignores keys");
  for (int64_t t = 16; t <= 1000; t += 16) {
    none.OnPadPresence(false, t);
    none.Settle(t);
  }
  Check(none.IsKbm(Mode::kAuto), "no controller: stays on keyboard and mouse frame after frame");
  // Pad input with no controller (autoplay's presses) still switches, with the usual hysteresis.
  none.OnPadInput(1100);
  none.Settle(1100);
  Check(!none.IsKbm(Mode::kAuto), "pad input still takes over with no controller");
  none.OnPadPresence(false, 1116);
  none.Settle(1116);
  Check(!none.IsKbm(Mode::kAuto), "and the absent controller does not take it straight back");
  none.OnKbmInput(1200);  // 100 ms after the pad
  none.Settle(1200);
  Check(!none.IsKbm(Mode::kAuto), "a key inside the hysteresis waits");
  none.Settle(1350);
  Check(none.IsKbm(Mode::kAuto), "and switches back 250 ms after the pad");

  DeviceSwitch pad;
  pad.OnPadPresence(true, 0);
  pad.Settle(0);
  Check(!pad.IsKbm(Mode::kAuto), "a controller connected: starts on the pad");
  pad.OnKbmInput(500);
  Check(pad.IsKbm(Mode::kAuto), "a controller connected: a key switches as before");
  pad.OnPadPresence(true, 600);
  Check(pad.IsKbm(Mode::kAuto), "a connected controller does not take the game back unused");

  // Unknown (no check yet) keeps the old default.
  DeviceSwitch unknown;
  unknown.Settle(0);
  Check(!unknown.IsKbm(Mode::kAuto), "nothing known about controllers: starts on the pad");

  // The last controller unplugged while it was in use: keyboard and mouse at once.
  DeviceSwitch unplugged;
  unplugged.OnPadPresence(true, 0);
  unplugged.OnPadInput(1000);
  unplugged.OnPadPresence(false, 1010);
  unplugged.Settle(1010);
  Check(unplugged.IsKbm(Mode::kAuto), "unplugging the controller switches to keyboard and mouse");
  unplugged.Settle(1500);
  Check(unplugged.IsKbm(Mode::kAuto), "and stays there");
  // Plugged back in: nothing changes until it is used.
  unplugged.OnPadPresence(true, 2000);
  unplugged.Settle(2000);
  Check(unplugged.IsKbm(Mode::kAuto), "plugging one in does not switch by itself");
  unplugged.OnPadInput(2100);
  Check(!unplugged.IsKbm(Mode::kAuto), "using it does");
}

// On the title screen the A keys (Enter, Space) press START, nowhere else, decided at the press.
void TestTitleStart() {
  TitleStart t;
  Check(t.Apply(0, true) == 0, "title, no keys: nothing");
  Check(t.Apply(kButtonA, true) == kStart, "title: A from the keys becomes START");
  Check(t.Apply(kButtonA, false) == kStart,
        "held while the title goes: stays START, never lands on the main menu as A");
  Check(t.Apply(0, false) == 0, "released: nothing");
  Check(t.Apply(kButtonA, false) == kButtonA, "main menu: A is A (Enter confirms)");
  Check(t.Apply(kButtonA, true) == kButtonA,
        "held into the title: stays A (the title ignores it, no surprise START)");
  Check(t.Apply(0, true) == 0, "released on the title");
  Check(t.Apply(kButtonA | kDpadDown, true) == (kStart | kDpadDown),
        "title: other keys pass through, A becomes START");
  Check(t.Apply(kDpadDown, true) == kDpadDown, "A released, another key held: no START");
  Check(t.Apply(kStart, true) == kStart, "Esc (START) on the title is untouched");
  Check(t.Apply(kButtonB, false) == kButtonB, "elsewhere nothing is changed");
  Check(t.Apply(kButtonA | kButtonB, false) == (kButtonA | kButtonB), "elsewhere A is untouched");
}

// In the front end's menus the START keys (Escape) press B, back; elsewhere (title, movies, levels)
// they stay START. Decided at the press (Dan: Esc did not leave the front end's Options screen).
void TestFrontEndBack() {
  FrontEndBack b;
  Check(b.Apply(0, true) == 0, "menus, no keys: nothing");
  Check(b.Apply(kStart, true) == kButtonB, "menus: Escape (START) becomes B");
  Check(b.Apply(kStart, false) == kButtonB, "held while a level loads: stays B, never pauses");
  Check(b.Apply(0, false) == 0, "released: nothing");
  Check(b.Apply(kStart, false) == kStart, "in a level (or title, or movie): Escape is START");
  Check(b.Apply(kStart, true) == kStart, "held into the menus: stays START");
  Check(b.Apply(0, true) == 0, "released in the menus");
  Check(b.Apply(kStart | kDpadDown, true) == (kButtonB | kDpadDown),
        "menus: other keys pass through, START becomes B");
  Check(b.Apply(kDpadDown, true) == kDpadDown, "START released, another key held: no B");
  Check(b.Apply(kButtonA, true) == kButtonA, "menus: A is untouched");
  Check(b.Apply(kButtonB, false) == kButtonB, "B (E) is B everywhere");
  Check(b.Apply(kButtonY, false) == kButtonY, "Q is Y everywhere");
}

// The title is DG_Splash by its whole name (review T2: not the demo's DG_Splash_Marketing).
void TestTitleSplashName() {
  Check(ShowsTitleSplash("FullscreenUI.Show( DG_Splash, 1 handler "), "the title's Show op");
  Check(ShowsTitleSplash("DG_Splash"), "the bare name");
  Check(ShowsTitleSplash("Show(DG_Splash)"), "the name between brackets");
  Check(!ShowsTitleSplash("FullscreenUI.Show( DG_Splash_Marketing, 1 handler "),
        "the demo's marketing splash is not the title");
  Check(!ShowsTitleSplash("Show( DG_SplashScreen "), "a longer name is not the title");
  Check(!ShowsTitleSplash("Show( XDG_Splash "), "a name ending in DG_Splash is not the title");
  Check(ShowsTitleSplash("Show( DG_Splash_Marketing ) Show( DG_Splash, "),
        "the title after a near miss in the same text");
  Check(!ShowsTitleSplash("CurrentUI.Show( DG_MainMenu "), "another dialog");
  Check(!ShowsTitleSplash("<Initiator>.Hide( "), "a Hide op");
}

void TestPadActivity() {
  Gamepad idle;
  Check(!IsPadActive(idle), "neutral pad is idle");
  Gamepad noise;
  noise.lx = 4000;
  noise.ry = -5000;
  noise.left_trigger = 20;
  Check(!IsPadActive(noise), "stick and trigger noise is idle");
  Gamepad stick;
  stick.rx = 12000;
  Check(IsPadActive(stick), "right stick past a quarter is use");
  Gamepad trigger;
  trigger.right_trigger = 200;
  Check(IsPadActive(trigger), "trigger is use");
  Gamepad button;
  button.buttons = kButtonA;
  Check(IsPadActive(button), "button is use");
}

void TestAimAssist() {
  Check(SuppressAimAssist(true, false), "mouse aiming: assist off");
  Check(!SuppressAimAssist(false, false), "pad: assist stays");
  Check(!SuppressAimAssist(false, true), "pad with keep: assist stays");
  Check(!SuppressAimAssist(true, true), "mouse with keep: assist stays");
  Check(IsAimAssistConstant("Camera.Constant[ConstCamera.AimAssistHeadingScale]"), "heading");
  Check(IsAimAssistConstant(".Constant[AimAssistPitchScale]"), "pitch");
  Check(IsAimAssistConstant(".Constant[AimAssistClamp]"), "clamp");
  Check(!IsAimAssistConstant(".Constant[AimAssistMinWindowWidth]"), "window size untouched");
  Check(!IsAimAssistConstant(".Constant[HeadingSpeedScale]"), "turn speed untouched");
}

void TestMovement() {
  KbmFrame f;
  MoveStick(true, false, false, false, false, 0.45, f);
  Check(f.move && f.lx == 0 && f.ly == 32767, "W is full forward");
  MoveStick(true, false, false, true, false, 0.45, f);
  Check(Near(std::hypot(f.lx, f.ly), 32767, 2) && f.lx > 0 && f.ly > 0, "W+D is unit length");
  MoveStick(false, true, true, false, true, 0.45, f);
  Check(Near(std::hypot(f.lx, f.ly), 32767 * 0.45, 2) && f.lx < 0 && f.ly < 0, "walk scales");
  MoveStick(true, true, false, false, false, 0.45, f);
  Check(f.move && f.lx == 0 && f.ly == 0, "W+S cancel but still own the stick");
  MoveStick(false, false, false, false, false, 0.45, f);
  Check(!f.move, "no keys: pad keeps the stick");

  Gamepad pad;
  pad.lx = 1234;
  pad.buttons = kButtonB;
  pad.left_trigger = 10;
  KbmFrame keys;
  keys.buttons = kButtonA;
  keys.right_trigger = true;
  Gamepad merged = MergePad(pad, keys);
  Check(merged.buttons == (kButtonA | kButtonB), "buttons OR");
  Check(merged.right_trigger == 255 && merged.left_trigger == 10, "triggers max");
  Check(merged.lx == 1234, "pad stick kept without movement keys");
  keys.move = true;
  keys.lx = -32767;
  merged = MergePad(pad, keys);
  Check(merged.lx == -32767 && merged.ly == 0, "movement keys replace the stick");
}

void TestMouseStick() {
  // 100 counts at 0.022 deg/count = 2.2 degrees. At 60 fps (10 ticks) against 240 deg/s full
  // deflection: 2.2 / (240 / 60) = 0.55. At 30 fps (20 ticks) the same counts over twice the
  // time are half the rate, so the turn per second of mouse travel is the same.
  Stick s60 = MouseToStick(100, 0, 0.022, 240.0, 10, false);
  Stick s30 = MouseToStick(100, 0, 0.022, 240.0, 20, false);
  Check(Near(s60.x, 0.55f), "60 fps rate");
  Check(Near(s30.x, 0.275f), "30 fps rate");
  Check(Near(s60.x * 10, s30.x * 20), "same degrees per count at 30 and 60 fps");
  Stick up = MouseToStick(0, -50, 0.022, 240.0, 10, false);
  Check(up.y > 0, "mouse up is stick up");
  Stick inverted = MouseToStick(0, -50, 0.022, 240.0, 10, true);
  Check(inverted.y < 0, "invert flips pitch");
  Stick big = MouseToStick(100000, 0, 0.022, 240.0, 10, false);
  Check(big.x == 1.0f, "clamped to full deflection");
  Stick none = MouseToStick(100, 0, 0.022, 240.0, 0, false);
  Check(none.x == 0.0f, "no ticks, no turn");
  Check(Near(StickAngle(0, 1), 0) && Near(StickAngle(1, 0), -90) && Near(StickAngle(-1, 0), 90),
        "angle matches the game's atan2(-x, y)");
  Check(Near(StickAngle(0, -1), 180), "straight down is +180");
}

void TestRawTurn() {
  Turn right = MouseToTurn(100, 0, 0.012, false, 0.5, false);
  Check(Near(right.yaw, -1.2) && right.pitch == 0.0, "mouse right: heading down 1.2 deg");
  Turn up = MouseToTurn(0, -100, 0.012, false, 0.5, false);
  Check(Near(up.pitch, 1.2), "mouse up: pitch up");
  Turn inverted = MouseToTurn(0, -100, 0.012, false, 0.5, true);
  Check(Near(inverted.pitch, -1.2), "invert flips pitch");
  Turn zoomed = MouseToTurn(100, -100, 0.012, true, 0.5, false);
  Check(Near(zoomed.yaw, -0.6) && Near(zoomed.pitch, 0.6), "zoom scales both axes");
  // Frame-rate independence: the same 600 counts split over 30 or 60 frames turn the same total.
  double at30 = 0.0;
  double at60 = 0.0;
  for (int i = 0; i < 30; ++i) {
    at30 += MouseToTurn(20, 0, 0.012, false, 0.5, false).yaw;
  }
  for (int i = 0; i < 60; ++i) {
    at60 += MouseToTurn(10, 0, 0.012, false, 0.5, false).yaw;
  }
  Check(Near(at30, at60) && Near(at60, -7.2), "same turn at 30 and 60 fps");
}

void TestPitchTurn() {
  Check(Near(ApplyPitchTurn(10.0, 2.0), 12.0), "free turn up");
  Check(Near(ApplyPitchTurn(-10.0, -2.0), -12.0), "free turn down");
  Check(Near(ApplyPitchTurn(88.0, 5.0), kPitchHardLimit), "stops at straight up");
  Check(Near(ApplyPitchTurn(-88.0, -5.0), -kPitchHardLimit), "stops at straight down");
  Check(Near(ApplyPitchTurn(89.0, -5.0), 84.0), "turning away from the stop is free");
  Check(Near(ApplyPitchTurn(95.0, 1.0), 95.0), "a pitch past the stop is not dragged back");
  Check(Near(ApplyPitchTurn(-95.0, -1.0), -95.0), "same below");
  Check(Near(ApplyPitchTurn(95.0, -1.0), 94.0), "from past the stop, turning back is free");
  Check(Near(ApplyPitchTurn(-95.0, 1.0), -94.0), "same below, turning back up");
  // The bug Dan hit: the game nudging the pitch each frame must never stop a turn. Simulate a
  // script that pulls the pitch 0.3 toward a resting -1 every frame while the mouse pushes up.
  double pitch = -1.0;
  for (int i = 0; i < 60; ++i) {
    pitch = ApplyPitchTurn(pitch, 1.0);
    pitch += (pitch > -1.0 ? -0.3 : 0.3);
  }
  Check(pitch > 30.0, "a script pull-back never pins the aim");
}

void TestTransitionCarry() {
  // A blend that pulls 60% of the way back to a fixed target every frame (as logged on a zoom
  // transition). The player turns 0.2 deg a frame for 30 frames: with the carry the view must end
  // up within a frame's turn of target + 6 deg; without it, it stays near the target.
  auto run = [](bool carry_on) {
    TransitionCarry carry;
    const double target = -96.0;
    double view = target;
    int64_t t = 0;
    carry.Start(t);
    for (int i = 0; i < 30; ++i, t += 16) {
      const double extra = carry_on ? carry.Carry(view, t, true) : 0.0;
      const double added = 0.2 + extra;
      const double written = view + added;
      carry.Wrote(written, added);
      view = written + 0.6 * (target - written);  // the game's blend
    }
    return view;
  };
  const double with = run(true);
  const double without = run(false);
  Check(with > without + 0.5, "the carry keeps turning through a blend");
  Check(std::fabs(without - (-96.0)) < 0.5, "without the carry the blend eats the turn");

  // Never more than the player put in: a game that resets to the target each frame (100% pull).
  TransitionCarry full;
  full.Start(0);
  double view = 0.0;
  double total_added = 0.0;
  for (int i = 0; i < 20; ++i) {
    const double added = 0.1 + full.Carry(view, i * 16, false);
    total_added += 0.1;
    const double written = view + added;
    full.Wrote(written, added);
    Check(written - 0.0 <= total_added + 1e-9, "the carry never exceeds the player's own turn");
    view = 0.0;
  }

  // The game pulls back further than our write (its own blend motion): only our part returns.
  TransitionCarry big;
  big.Start(0);
  big.Wrote(10.0, 0.1);
  Check(Near(big.Carry(9.0, 16, false), 0.1), "the carry is capped at what was written");

  // K4: the window ends after 1.5 s even while the game keeps pulling, so the carry stops.
  TransitionCarry endless;
  endless.Start(0);
  double ev = 0.0;
  double carried_late = 0.0;
  for (int64_t t = 0; t < 3000; t += 16) {
    const double extra = endless.Carry(ev, t, false);
    if (t > TransitionCarry::kMaxMs) {
      carried_late += std::fabs(extra);
    }
    const double written = ev + 0.2 + extra;
    endless.Wrote(written, 0.2 + extra);
    ev = written - 0.6 * written;  // keeps pulling 60% back toward 0
  }
  Check(carried_late == 0.0, "no carry after the 1.5 s window, however long the pull lasts");

  // A clamp (the game holds the pitch at +50) inside a window: nothing banks against it, so
  // turning back leaves the limit at once.
  TransitionCarry clamp;
  clamp.Start(0);
  double cp = 48.0;
  int64_t ct = 0;
  for (int i = 0; i < 20; ++i, ct += 16) {
    const double added = 1.0 + clamp.Carry(cp, ct, false);
    clamp.Wrote(cp + added, added);
    cp = std::min(cp + added, 50.0);
  }
  const double down = -1.0 + clamp.Carry(cp, ct, false);
  Check(cp == 50.0 && Near(down, -1.0),
        "after pushing into a clamp, turning back is the whole turn: nothing was banked");

  // Outside a transition nothing is carried (a pitch clamp must win).
  TransitionCarry idle;
  idle.Wrote(51.0, 1.0);
  Check(idle.Carry(50.0, 0, false) == 0.0, "no carry without a transition");

  // Game motion further the same way as our turn is not an undo, so nothing is added.
  TransitionCarry along;
  along.Start(0);
  along.Wrote(10.0, -0.5);
  Check(along.Carry(9.6, 16, false) == 0.0, "motion along our turn is not carried");

  // Settles: three frames where the game keeps our write end the window early.
  TransitionCarry settle;
  settle.Start(0);
  for (int i = 1; i <= 3; ++i) {
    settle.Wrote(5.0, 0.1);
    (void)settle.Carry(5.0, i * 16, false);
  }
  Check(!settle.Active(4 * 16), "the window ends once the blend stops pulling");
  // Heading wrap: an undo across +/-180 is measured the short way.
  TransitionCarry wrap;
  wrap.Start(0);
  wrap.Wrote(-179.9, 0.3);  // turned left from 179.8 across the seam
  Check(Near(wrap.Carry(179.9, 16, true), 0.2), "wrap-around undo");
}

void TestGameplayGate() {
  // Gameplay: the camera script reads the heading each frame, so raw aim writes.
  GameplayCameraGate gate;
  gate.OnHeadingRead();
  Check(ShouldWriteCamera(true, true, gate.TakeFrame()), "gameplay frame: raw aim writes");
  // Paused (or a movie, or a menu): no heading reads, so no writes, however much the mouse moves.
  int writes_while_paused = 0;
  for (int frame = 0; frame < 120; ++frame) {
    writes_while_paused += ShouldWriteCamera(true, true, gate.TakeFrame());
  }
  Check(writes_while_paused == 0, "paused frames never write the camera");
  // Resume: the first gameplay frame writes again.
  gate.OnHeadingRead();
  gate.OnHeadingRead();
  Check(ShouldWriteCamera(true, true, gate.TakeFrame()), "writes again after resume");
  Check(!gate.TakeFrame(), "a frame's reads are used once");
  Check(!ShouldWriteCamera(false, true, true), "pad mode never writes");
  Check(!ShouldWriteCamera(true, false, true), "stick aim never writes the camera");

  // The motion of refused frames is dropped, not saved for later: a model of BuildFrame.
  double heading = 0.0;
  GameplayCameraGate g2;
  for (int frame = 0; frame < 60; ++frame) {  // paused, mouse circling
    const double motion = (frame % 2 ? 1.0 : -2.0);
    if (ShouldWriteCamera(true, true, g2.TakeFrame())) {
      heading += motion;
    }
  }
  Check(heading == 0.0, "the view has not turned after a pause with the mouse moving");
}

void TestPadInUse() {
  Gamepad rest;
  Gamepad gentle;
  gentle.rx = 32767 / 5;  // 20%: under the quarter that counts as "active"
  Check(!IsPadActive(gentle), "gentle aim is not 'active'");
  Check(IsPadInUse(rest, gentle), "but a move of more than a tenth is use");
  Check(!IsPadInUse(gentle, gentle), "holding it still is not");
  Gamepad noise = rest;
  noise.lx = 1500;
  Check(!IsPadInUse(rest, noise), "small jitter is not use");
}

}  // namespace

int main() {
  TestDeviceSwitch();
  TestPadPresence();
  TestTitleStart();
  TestFrontEndBack();
  TestTitleSplashName();
  TestPadActivity();
  TestAimAssist();
  TestMovement();
  TestMouseStick();
  TestRawTurn();
  TestPitchTurn();
  TestTransitionCarry();
  TestGameplayGate();
  TestPadInUse();
  if (g_failures == 0) {
    std::printf("kbm_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
