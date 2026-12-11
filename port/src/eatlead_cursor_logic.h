// eatlead - when the mouse pointer shows over the game's window, without the SDK or SDL, so it can
// be unit tested (port/tests/cursor_logic_test.cpp). eatlead_cursor.cpp feeds it and applies it.

#pragma once

#include <cmath>

namespace eatlead::cursor {

// What the pointer was hidden for, for the log.
enum class Cause { kNone, kKeyboard, kPad };

inline const char* CauseName(Cause cause) {
  switch (cause) {
    case Cause::kKeyboard:
      return "keyboard";
    case Cause::kPad:
      return "controller";
    case Cause::kNone:
      break;
  }
  return "nothing";
}

// The device used last decides, as for the button prompts: a key or the controller hides the
// pointer, moving the mouse, a mouse button or the wheel shows it again. Before any input it shows,
// as the SDK left it: a pointer that is wrongly hidden comes back with a nudge, one that is wrongly
// shown is the bug as it was.
//
// Positions are desktop coordinates, so a window that moves or changes size under a still mouse
// (fullscreen on and off) is not movement. The pointer has to travel kMinTravel pixels from where the
// first motion after hiding found it, so a desk bump doesn't bring it back.
class Rule {
 public:
  static constexpr float kMinTravel = 4.0f;

  // Each returns true when the pointer's visibility changed.
  bool OnKey() { return Hide(Cause::kKeyboard); }
  bool OnPad() { return Hide(Cause::kPad); }
  bool OnMouseButton() { return Show(); }
  // A mouse motion event; x, y: where the pointer is now on the desktop.
  bool OnPointer(float x, float y) {
    if (visible_) {
      return false;
    }
    if (!anchored_) {
      anchored_ = true;
      anchor_x_ = x;
      anchor_y_ = y;
      return false;
    }
    if (std::fabs(x - anchor_x_) + std::fabs(y - anchor_y_) < kMinTravel) {
      return false;
    }
    return Show();
  }

  bool Visible() const { return visible_; }
  // Why it is hidden; kNone while it shows.
  Cause HiddenBy() const { return visible_ ? Cause::kNone : cause_; }

 private:
  bool Hide(Cause cause) {
    cause_ = cause;
    // Measured again from the next motion: the pointer may have moved while it showed.
    anchored_ = false;
    if (!visible_) {
      return false;
    }
    visible_ = false;
    return true;
  }
  bool Show() {
    if (visible_) {
      return false;
    }
    visible_ = true;
    return true;
  }

  bool visible_ = true;
  Cause cause_ = Cause::kNone;
  bool anchored_ = false;
  float anchor_x_ = 0.0f;
  float anchor_y_ = 0.0f;
};

// What to do with SDL's pointer, given the rule and the SDK's pointer mode. The SDK hides it itself
// for mouse look (locked) and after its idle timeout (ui.cursor_timeout); the port adds hiding and
// undoes only its own:
// - the rule hides: hide it whenever SDL shows it (also after the SDK showed it again, leaving
//   mouse look for a menu);
// - the rule has just turned to showing (the mouse was used): show it, except in mouse look, where
//   it stays captured and hidden. Not on later checks, so the SDK's idle timeout keeps working.
enum class Action { kNone, kHide, kShow };

inline Action Decide(bool rule_visible, bool just_shown, bool sdl_visible, bool mouse_look) {
  if (!rule_visible) {
    return sdl_visible ? Action::kHide : Action::kNone;
  }
  return just_shown && !sdl_visible && !mouse_look ? Action::kShow : Action::kNone;
}

}  // namespace eatlead::cursor
