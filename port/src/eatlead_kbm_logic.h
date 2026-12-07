// eatlead - keyboard and mouse: the decisions, kept free of guest memory and SDK types so
// port/tests/kbm_logic_test.cpp can check them. See notes/kbm.md.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string_view>

namespace eatlead::kbm {

// XInput wButtons bits.
inline constexpr uint16_t kDpadUp = 0x0001;
inline constexpr uint16_t kDpadDown = 0x0002;
inline constexpr uint16_t kDpadLeft = 0x0004;
inline constexpr uint16_t kDpadRight = 0x0008;
inline constexpr uint16_t kStart = 0x0010;
inline constexpr uint16_t kBack = 0x0020;
inline constexpr uint16_t kLeftThumb = 0x0040;
inline constexpr uint16_t kRightThumb = 0x0080;
inline constexpr uint16_t kLeftShoulder = 0x0100;
inline constexpr uint16_t kRightShoulder = 0x0200;
inline constexpr uint16_t kButtonA = 0x1000;
inline constexpr uint16_t kButtonB = 0x2000;
inline constexpr uint16_t kButtonX = 0x4000;
inline constexpr uint16_t kButtonY = 0x8000;

// XINPUT_GAMEPAD in host byte order.
struct Gamepad {
  uint16_t buttons = 0;
  uint8_t left_trigger = 0;
  uint8_t right_trigger = 0;
  int16_t lx = 0;
  int16_t ly = 0;
  int16_t rx = 0;
  int16_t ry = 0;

  bool operator==(const Gamepad&) const = default;
};

enum class Mode { kAuto, kKbm, kPad };

// Which device the player is using. Times are milliseconds on any monotonic clock. A switch needs
// input from the other device at least kHysteresisMs after the last input from the active one, so
// a pad that is touched while typing (or a key bumped while holding the pad) does not flicker.
class DeviceSwitch {
 public:
  static constexpr int64_t kHysteresisMs = 250;

  void OnKbmInput(int64_t now_ms) {
    last_kbm_ms_ = now_ms;
    if (!kbm_ && now_ms - last_pad_ms_ >= kHysteresisMs) {
      kbm_ = true;
    }
  }
  void OnPadInput(int64_t now_ms) {
    last_pad_ms_ = now_ms;
    if (kbm_ && now_ms - last_kbm_ms_ >= kHysteresisMs) {
      kbm_ = false;
    }
  }
  // True when keyboard and mouse own the game: always in kbm mode, never in pad mode, and in auto
  // mode when they were used last. Starts on the pad until a key or the mouse is used.
  bool IsKbm(Mode mode) const {
    switch (mode) {
      case Mode::kKbm:
        return true;
      case Mode::kPad:
        return false;
      case Mode::kAuto:
        break;
    }
    return kbm_;
  }

 private:
  bool kbm_ = false;
  int64_t last_kbm_ms_ = INT64_MIN / 2;
  int64_t last_pad_ms_ = INT64_MIN / 2;
};

// Pad "in use": any button, a trigger past the XInput threshold, or a stick past a quarter. A
// resting stick's noise must not count, or a pad on the desk would keep stealing KBM back.
inline bool IsPadActive(const Gamepad& pad) {
  constexpr int kStick = 32767 / 4;
  constexpr int kTrigger = 30;
  auto deflected = [](int x, int y) { return x * x + y * y > kStick * kStick; };
  return pad.buttons != 0 || pad.left_trigger > kTrigger || pad.right_trigger > kTrigger ||
         deflected(pad.lx, pad.ly) || deflected(pad.rx, pad.ry);
}

// The game's aim assist lives in camera script constants. With the mouse they must read 0, both
// the "pull" (scales) and the "friction" (clamp).
inline bool IsAimAssistConstant(std::string_view name) {
  for (std::string_view key : {"AimAssistHeadingScale", "AimAssistPitchScale", "AimAssistClamp"}) {
    if (name.find(key) != std::string_view::npos) {
      return true;
    }
  }
  return false;
}

// Aim assist is removed only while the mouse aims and the player has not asked to keep it. Pad
// players always keep the retail value.
inline bool SuppressAimAssist(bool kbm_active, bool keep_aim_assist) {
  return kbm_active && !keep_aim_assist;
}

// What the keyboard and mouse ask of the pad this frame.
struct KbmFrame {
  uint16_t buttons = 0;
  bool left_trigger = false;
  bool right_trigger = false;
  bool move = false;  // a movement key is down, lx/ly replace the pad's left stick
  int16_t lx = 0;
  int16_t ly = 0;
};

// Movement keys to a left stick: unit length (diagonals normalised), scaled down while walking.
inline void MoveStick(bool forward, bool back, bool left, bool right, bool walk, double walk_scale,
                      KbmFrame& out) {
  const int x = (right ? 1 : 0) - (left ? 1 : 0);
  const int y = (forward ? 1 : 0) - (back ? 1 : 0);
  out.move = forward || back || left || right;
  if (x == 0 && y == 0) {
    out.lx = out.ly = 0;
    return;
  }
  const double length = std::sqrt(static_cast<double>(x * x + y * y));
  const double scale = 32767.0 * (walk ? std::clamp(walk_scale, 0.0, 1.0) : 1.0) / length;
  out.lx = static_cast<int16_t>(std::lround(x * scale));
  out.ly = static_cast<int16_t>(std::lround(y * scale));
}

// The pad the game sees: the real pad with the keyboard ORed in. Movement keys replace the left
// stick only while held, so the pad's stick still works when they are up.
inline Gamepad MergePad(const Gamepad& pad, const KbmFrame& kbm) {
  Gamepad out = pad;
  out.buttons = static_cast<uint16_t>(out.buttons | kbm.buttons);
  if (kbm.left_trigger) {
    out.left_trigger = 255;
  }
  if (kbm.right_trigger) {
    out.right_trigger = 255;
  }
  if (kbm.move) {
    out.lx = kbm.lx;
    out.ly = kbm.ly;
  }
  return out;
}

// Mouse motion to a right-stick reading (stick aim, the fallback). A mouse count is a
// displacement: dx counts turn the view dx * degrees_per_count. The stick is a rate, so that turn
// is spread over the frame's duration (ticks at 600 per second) against the turn rate full
// deflection stands for. That keeps the result the same at 30 and 60 fps. Stick y is up-positive,
// mouse y down-positive.
struct Stick {
  float x = 0.0f;
  float y = 0.0f;
};
inline Stick MouseToStick(double dx, double dy, double degrees_per_count,
                          double full_turn_deg_per_s, uint32_t ticks, bool invert_y) {
  if (ticks == 0 || full_turn_deg_per_s <= 0.0) {
    return {};
  }
  const double seconds = ticks / 600.0;
  const double per_count = degrees_per_count / (full_turn_deg_per_s * seconds);
  const double x = std::clamp(dx * per_count, -1.0, 1.0);
  const double y = std::clamp(-dy * per_count * (invert_y ? -1.0 : 1.0), -1.0, 1.0);
  return {static_cast<float>(x), static_cast<float>(y)};
}

// Raw aim: mouse counts to a camera turn in degrees. No time term at all, so the turn per count is
// the same at any frame rate. The game's heading grows to the left and its pitch grows upward, so
// mouse right / mouse up are negative / positive. Zooming scales the turn by zoom_scale.
struct Turn {
  double yaw = 0.0;
  double pitch = 0.0;
};
inline Turn MouseToTurn(double dx, double dy, double degrees_per_count, bool zoomed,
                        double zoom_scale, bool invert_y) {
  const double scale = degrees_per_count * (zoomed ? zoom_scale : 1.0);
  return {-dx * scale, -dy * scale * (invert_y ? -1.0 : 1.0)};
}

// The camera script clamps pitch to the game's own limits, which change with context (cover,
// zoom, turrets). Raw aim writes the pitch before the script runs, so a push past a limit shows up
// next frame as the script pulling the pitch back toward 0. The limiter learns that limit from the
// pull-back and holds raw aim to it for a short while, so the camera rests on the limit instead of
// bouncing off it every frame.
class PitchLimiter {
 public:
  static constexpr int64_t kHoldMs = 500;
  static constexpr double kHardLimit = 89.0;  // never look past straight up or down

  // pitch_now: the camera pitch at the start of this frame, after last frame's script.
  // Returns the pitch to write for this frame's turn.
  double Apply(double pitch_now, double turn, int64_t now_ms) {
    if (wrote_ && last_turn_ != 0.0) {
      const double pulled = pitch_now - written_;
      const bool pulled_back = (last_turn_ > 0.0 && pulled < -0.01) ||
                               (last_turn_ < 0.0 && pulled > 0.01);
      // A limit holds the pitch at the same value frame after frame; recoil and other script
      // nudges do not. Two pull-backs to the same pitch confirm a limit.
      if (pulled_back) {
        const bool up = last_turn_ > 0.0;
        double& candidate = up ? upper_candidate_ : lower_candidate_;
        if (std::fabs(candidate - pitch_now) < 0.05) {
          (up ? upper_ : lower_) = pitch_now;
          (up ? upper_until_ms_ : lower_until_ms_) = now_ms + kHoldMs;
        }
        candidate = pitch_now;
      }
    }
    double target = pitch_now + turn;
    double upper = kHardLimit;
    double lower = -kHardLimit;
    if (now_ms < upper_until_ms_) {
      upper = std::min(upper, upper_);
    }
    if (now_ms < lower_until_ms_) {
      lower = std::max(lower, lower_);
    }
    // Only stop a turn that goes further past a limit; never drag a pitch the game set back in.
    if (turn > 0.0 && target > upper) {
      target = std::max(pitch_now, upper);
    } else if (turn < 0.0 && target < lower) {
      target = std::min(pitch_now, lower);
    }
    if (turn != 0.0) {
      written_ = target;
      wrote_ = true;
    }
    last_turn_ = turn;
    if ((turn > 0.0 && now_ms < upper_until_ms_) || (turn < 0.0 && now_ms < lower_until_ms_)) {
      // Still pushing into a known limit: keep it alive.
      (turn > 0.0 ? upper_until_ms_ : lower_until_ms_) = now_ms + kHoldMs;
    }
    return target;
  }

  // The limits in force at now_ms (the hard limit when none is learned).
  double Upper(int64_t now_ms) const { return now_ms < upper_until_ms_ ? upper_ : kHardLimit; }
  double Lower(int64_t now_ms) const { return now_ms < lower_until_ms_ ? lower_ : -kHardLimit; }

 private:
  bool wrote_ = false;
  double written_ = 0.0;
  double last_turn_ = 0.0;
  double upper_ = kHardLimit;
  double lower_ = -kHardLimit;
  double upper_candidate_ = 1e9;
  double lower_candidate_ = 1e9;
  int64_t upper_until_ms_ = INT64_MIN / 2;
  int64_t lower_until_ms_ = INT64_MIN / 2;
};

// The game's stick angle (0x8209E240): atan2(-x, y) in degrees, wrapped to (-180, 180].
inline float StickAngle(float x, float y) {
  float degrees = std::atan2(-x, y) * 57.29578f;
  if (degrees <= -180.0f) {
    degrees += 360.0f;
  }
  return degrees;
}

}  // namespace eatlead::kbm
