// eatlead - keyboard and mouse: the decisions, kept free of guest memory and SDK types so
// port/tests/kbm_logic_test.cpp can check them. See notes/kbm.md.

#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "eatlead_pad.h"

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

using Gamepad = pad::Gamepad;

enum class Mode { kAuto, kKbm, kPad };

// Which device the player is using. Times are milliseconds on any monotonic clock. A switch needs
// input from the other device at least kHysteresisMs after the last input from the active one, so
// a pad that is touched while typing (or a key bumped while holding the pad) does not flicker.
class DeviceSwitch {
 public:
  static constexpr int64_t kHysteresisMs = 250;

  // The device used last takes over once the other has been quiet for kHysteresisMs. Input inside
  // that window is remembered, not dropped: a key pressed just after a pad press switches to the
  // keyboard 250 ms after the pad went quiet (Settle), not only at the next key.
  void OnKbmInput(int64_t now_ms) {
    last_kbm_ms_ = now_ms;
    Settle(now_ms);
  }
  void OnPadInput(int64_t now_ms) {
    last_pad_ms_ = now_ms;
    Settle(now_ms);
  }
  // Every frame: whether a controller is plugged in. With none, keyboard and mouse are all the
  // player has, so they take over at once, at start-up (the prompts show keys before the first key
  // press) and when the last controller is unplugged. Plugging one in changes nothing until it is
  // used. Until the first call nothing is known, and the pad stays the default.
  void OnPadPresence(bool present, int64_t now_ms) {
    if (!present && pad_present_ != 0) {
      kbm_ = true;
      last_kbm_ms_ = std::max(last_kbm_ms_, now_ms);
    }
    pad_present_ = present ? 1 : 0;
  }
  // Every frame, so a switch held back by the hysteresis happens when it runs out.
  void Settle(int64_t now_ms) {
    if (!kbm_ && last_kbm_ms_ > last_pad_ms_ && now_ms - last_pad_ms_ >= kHysteresisMs) {
      kbm_ = true;
    } else if (kbm_ && last_pad_ms_ > last_kbm_ms_ && now_ms - last_kbm_ms_ >= kHysteresisMs) {
      kbm_ = false;
    }
  }
  // True when keyboard and mouse own the game: always in kbm mode, never in pad mode, and in auto
  // mode when they were used last. Starts on the pad until a key or the mouse is used, or until
  // OnPadPresence says no controller is plugged in.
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
  int pad_present_ = -1;  // -1 not known yet, 0 no controller, 1 a controller
};

// A dialog Show op's debug text names the title screen: DG_Splash as a whole name (the printer
// gives "FullscreenUI.Show( DG_Splash, 1 handler "). The demo's DG_Splash_Marketing, in the disc's
// data too, is not the title.
inline bool ShowsTitleSplash(std::string_view text) {
  constexpr std::string_view kName = "DG_Splash";
  auto name_char = [](char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  };
  for (size_t at = text.find(kName); at != std::string_view::npos; at = text.find(kName, at + 1)) {
    const size_t end = at + kName.size();
    if ((at == 0 || !name_char(text[at - 1])) && (end == text.size() || !name_char(text[end]))) {
      return true;
    }
  }
  return false;
}

// The title screen ("Press START") takes only START, and A does nothing there. So on the title the
// keys bound to A (Enter and Space by default) press START instead: a keyboard player presses
// Enter. Only keys bound to A, so a player who moved Enter to another action keeps that action.
// The choice is made when the key goes down and kept until it is released: a key that pressed
// START on the title stays START while the main menu comes up, so it never lands there as an A
// press on the first item, and a key held down before the title came up stays A.
class TitleStart {
 public:
  // keys: the pad buttons the keys press this frame. title_up: the title screen holds the game.
  uint16_t Apply(uint16_t keys, bool title_up) {
    if ((keys & kButtonA) == 0) {
      held_ = false;
      return keys;
    }
    if (!held_) {
      held_ = true;
      as_start_ = title_up;
    }
    return as_start_ ? static_cast<uint16_t>((keys & ~kButtonA) | kStart) : keys;
  }

 private:
  bool held_ = false;
  bool as_start_ = false;
};

// In the front end's menus (the main menu and its screens, such as Options) the keys bound to START
// (Escape by default) press B, back, as Escape does in the PC Settings menu: the game's menus go
// back on B, so a keyboard player's Escape leaves a screen. Not on the title screen (START starts
// the game there), not while a movie plays (START skips it), and never on a level's map, where
// START pauses and the cutscene skip is Escape, then Q. Decided when the key goes down and kept
// until it is released, like TitleStart: an Escape held while the main menu turns into a level
// stays B, and one held into the front end stays START.
class FrontEndBack {
 public:
  // keys: the pad buttons the keys press this frame. menus: the front end's menus have the input.
  uint16_t Apply(uint16_t keys, bool menus) {
    if ((keys & kStart) == 0) {
      held_ = false;
      return keys;
    }
    if (!held_) {
      held_ = true;
      as_back_ = menus;
    }
    return as_back_ ? static_cast<uint16_t>((keys & ~kStart) | kButtonB) : keys;
  }

 private:
  bool held_ = false;
  bool as_back_ = false;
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

// Pad "in use" for the device switch: active (above), or a stick moved more than a tenth since the
// last poll, so gentle aiming under a quarter deflection still takes the game back from the mouse.
inline bool IsPadInUse(const Gamepad& previous, const Gamepad& pad) {
  constexpr int kChange = 32767 / 10;
  auto moved = [](int a, int b) { return std::abs(a - b) > kChange; };
  return IsPadActive(pad) || moved(previous.lx, pad.lx) || moved(previous.ly, pad.ly) ||
         moved(previous.rx, pad.rx) || moved(previous.ry, pad.ry);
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

// Raw aim writes the camera only while the gameplay camera script runs. That script reads the main
// camera's current heading (camera variable 26) every gameplay frame; in movies, menus and the pause
// screen it does not. Without this, mouse motion in the pause menu turns the view the player comes
// back to, and a cinematic camera on the main camera's stack could be written. The hook on the
// camera variable getter calls OnHeadingRead; InputTick calls TakeFrame once per frame. A frame the
// gate refuses drops its motion rather than saving it.
class GameplayCameraGate {
 public:
  void OnHeadingRead() { reads_.fetch_add(1, std::memory_order_relaxed); }
  // Whether the gameplay camera ran since the last call.
  bool TakeFrame() { return reads_.exchange(0, std::memory_order_relaxed) > 0; }

 private:
  std::atomic<uint32_t> reads_{0};
};

inline bool ShouldWriteCamera(bool kbm_active, bool raw_aim, bool gameplay_camera_ran) {
  return kbm_active && raw_aim && gameplay_camera_ran;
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

// Raw aim's only pitch stop: never past straight up or down. The game's own limits are left to
// the camera script, which runs after the write. (A limiter that learned limits from the script
// pulling the pitch back mistook the camera's normal pitch adjustments for limits and pinned the
// aim, notes/kbm.md 4.5.) A turn back toward level is never blocked, and a pitch the game set past
// the stop is never dragged back.
inline constexpr double kPitchHardLimit = 89.0;
inline double ApplyPitchTurn(double pitch_now, double turn) {
  const double target = pitch_now + turn;
  if (turn > 0.0 && target > kPitchHardLimit) {
    return std::max(pitch_now, kPitchHardLimit);
  }
  if (turn < 0.0 && target < -kPitchHardLimit) {
    return std::min(pitch_now, -kPitchHardLimit);
  }
  return target;
}

// Camera transitions (zoom in/out push and pop a camera state, then blend for about half a
// second) pull the view back toward the blend's own target every frame, undoing most of a raw
// turn. While a transition is on, whatever the game took back from last frame's write is added
// again, so mouse movement is never lost. It is capped at what was written, so it can only hold
// the player's own turn, never add to it. Outside transitions nothing is carried: there a pull-back
// is the game's clamp (pitch limits), which must win. Angles are degrees; heading differences
// wrap.
class TransitionCarry {
 public:
  static constexpr int64_t kMaxMs = 1500;
  static constexpr int kSettledFrames = 3;
  static constexpr double kEpsilon = 0.002;

  void Start(int64_t now_ms) {
    until_ms_ = now_ms + kMaxMs;
    settled_ = 0;
  }
  bool Active(int64_t now_ms) const { return now_ms < until_ms_; }

  // before: this frame's angle before the write. Returns the amount to add on top of the turn.
  double Carry(double before, int64_t now_ms, bool wrap) {
    const bool held_still = have_before_ && std::fabs(before - prev_before_) < kEpsilon;
    prev_before_ = before;
    have_before_ = true;
    if (!have_prev_ || !Active(now_ms)) {
      return 0.0;
    }
    double undone = prev_after_ - before;
    if (wrap) {
      undone -= 360.0 * std::floor((undone + 180.0) / 360.0);
    }
    if (std::fabs(undone) < kEpsilon) {
      if (++settled_ >= kSettledFrames) {
        until_ms_ = now_ms;  // the blend is over
      }
      return 0.0;
    }
    settled_ = 0;
    if (held_still) {
      // The game put the angle back exactly where it was: a clamp (a pitch limit), not a blend.
      // Carry nothing, so no turn banks up against the limit.
      prev_added_ = 0.0;
      return 0.0;
    }
    if (prev_added_ == 0.0 || (undone > 0.0) != (prev_added_ > 0.0)) {
      return 0.0;  // the game moved the other way (its own motion), not an undo of ours
    }
    return std::min(std::fabs(undone), std::fabs(prev_added_)) * (undone > 0.0 ? 1.0 : -1.0);
  }

  // What was written this frame and how much of it was ours (turn + carry).
  void Wrote(double after, double added) {
    have_prev_ = true;
    prev_after_ = after;
    prev_added_ = added;
  }
  void Forget() { have_prev_ = false; }

 private:
  int64_t until_ms_ = INT64_MIN / 2;
  int settled_ = 0;
  bool have_prev_ = false;
  double prev_after_ = 0.0;
  double prev_added_ = 0.0;
  bool have_before_ = false;
  double prev_before_ = 0.0;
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
