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

void TestPitchLimiter() {
  // A game that clamps pitch at +30: the "script" pulls anything above 30 back to 30.
  auto script = [](double p) { return std::min(p, 30.0); };
  PitchLimiter lim;
  double pitch = 25.0;
  int64_t t = 0;
  double max_written = 0.0;
  int frames_over = 0;
  for (int i = 0; i < 30; ++i, t += 16) {
    const double written = lim.Apply(pitch, 2.0, t);
    max_written = std::max(max_written, written);
    if (written > 30.0 + 1e-6) {
      ++frames_over;
    }
    pitch = script(written);
  }
  Check(Near(pitch, 30.0), "rests on the game's limit");
  Check(frames_over <= 2, "learns the limit after two pull-backs");
  Check(Near(lim.Upper(t), 30.0), "learned upper limit");
  // Turning back down is never blocked by the learned upper limit.
  const double down = lim.Apply(pitch, -5.0, t);
  Check(Near(down, 25.0), "turning away from the limit is free");

  // The game moved the pitch past the learned limit (new context): pushing on never drags it back.
  const double beyond = lim.Apply(40.0, 1.0, t);
  Check(Near(beyond, 40.0), "a pitch the game set beyond the limit is left alone");

  // The same at a lower limit of -20.
  PitchLimiter low;
  double lp = -15.0;
  for (int i = 0; i < 20; ++i) {
    lp = std::max(low.Apply(lp, -2.0, i * 16), -20.0);
  }
  Check(Near(low.Lower(19 * 16), -20.0), "learned lower limit");
  Check(Near(low.Apply(-30.0, -1.0, 20 * 16), -30.0), "a pitch below the lower limit is left alone");

  // A slow turn the game accepts is never mistaken for a limit.
  PitchLimiter slow;
  double sp = 0.0;
  for (int i = 0; i < 100; ++i) {
    sp = slow.Apply(sp, 0.02, i * 16);
  }
  Check(slow.Upper(100 * 16) == PitchLimiter::kHardLimit && Near(sp, 2.0), "slow turn is free");

  // Recoil: one random kick back while pulling down is not a limit.
  PitchLimiter recoil;
  double p = 0.0;
  t = 0;
  p = recoil.Apply(p, -1.0, t) + 0.7;  // script kicks up by 0.7
  t += 16;
  p = recoil.Apply(p, -1.0, t) + 0.3;  // a different kick
  t += 16;
  p = recoil.Apply(p, -1.0, t);
  Check(recoil.Lower(t) == -PitchLimiter::kHardLimit, "recoil does not become a limit");

  // The hard limit stops a runaway even without the game clamping.
  PitchLimiter hard;
  double q = 80.0;
  for (int i = 0; i < 10; ++i) {
    q = hard.Apply(q, 5.0, i * 16);
  }
  Check(q <= PitchLimiter::kHardLimit, "never past the hard limit");
  // A learned limit expires once the player stops pushing into it.
  PitchLimiter expire;
  double r = 25.0;
  for (int i = 0; i < 10; ++i) {
    r = std::min(expire.Apply(r, 2.0, i * 16), 30.0);
  }
  Check(Near(expire.Upper(160 + PitchLimiter::kHoldMs + 1), PitchLimiter::kHardLimit),
        "learned limit expires");
}

}  // namespace

int main() {
  TestDeviceSwitch();
  TestPadActivity();
  TestAimAssist();
  TestMovement();
  TestMouseStick();
  TestRawTurn();
  TestPitchLimiter();
  if (g_failures == 0) {
    std::printf("kbm_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
