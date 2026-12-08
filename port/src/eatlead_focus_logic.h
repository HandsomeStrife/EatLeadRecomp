// eatlead - when the focus pause presses START, without the SDK, so it can be unit tested
// (port/tests/focus_logic_test.cpp). eatlead_focus.cpp feeds it from game_state.

#pragma once

namespace eatlead::focus {

// What the game is doing this frame.
struct PauseInputs {
  bool in_level = false;          // the current map is not the front end
  bool world_ticking = false;     // not loading, not inside a modal menu loop
  bool paused = false;            // the game's own pause flag (pause menu, tutorial popups)
  bool movie = false;             // PlayMovie's loop is running
  bool gameplay_camera = false;   // the player camera script ran (it does every gameplay frame)
  bool cutscene = false;          // an in-engine cutscene is running
  bool cutscene_skippable = false;  // and the content lets START skip it
};

// Why START must not be pressed now, or nullptr when it opens the pause menu. START only means
// "pause" in plain gameplay and in cutscenes the content does not let START skip. Everywhere else
// (front end, movies, skippable cutscenes, and any screen that runs without the player camera, such
// as a death or mission-end screen) it confirms, skips or retries.
inline const char* WhyNotPause(const PauseInputs& in) {
  if (!in.in_level) {
    return "not in a level";
  }
  if (!in.world_ticking) {
    return "loading or in a menu loop";
  }
  if (in.paused) {
    return "already paused";
  }
  if (in.movie) {
    return "movie";
  }
  if (in.cutscene) {
    return in.cutscene_skippable ? "skippable cutscene" : nullptr;
  }
  if (!in.gameplay_camera) {
    return "not in gameplay (player camera not running)";
  }
  return nullptr;
}

class FocusPause {
 public:
  enum class Event { kNone, kLost, kLostPending, kGained };

  struct Result {
    Event event = Event::kNone;
    bool press_start = false;
  };

  // Once per frame. `enabled` is eatlead.pause_on_focus_loss.
  Result OnFrame(bool focused, bool enabled, const PauseInputs& in) {
    Result out;
    if (focused != was_focused_) {
      was_focused_ = focused;
      pending_ = !focused && enabled;
      out.event = focused ? Event::kGained : (pending_ ? Event::kLostPending : Event::kLost);
    }
    if (pending_ && WhyNotPause(in) == nullptr) {
      pending_ = false;
      out.press_start = true;
    }
    return out;
  }

  bool pending() const { return pending_; }

 private:
  bool was_focused_ = true;
  bool pending_ = false;
};

}  // namespace eatlead::focus
