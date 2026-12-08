// eatlead - resume where you left off: the menu walk, without the SDK, so it can be unit tested
// (port/tests/resume_logic_test.cpp). eatlead_resume.cpp feeds it from the game.
//
// It presses through the game's own Continue, and only ever presses the next button once the game
// has shown what the logging pass (notes/savestate.md section 3) says comes before it:
//
//   title (front end map, game paused)   -> START
//   DG_MainMenu shown                    -> A   (the first item)
//   save op 13, then save op 3           -> A   (op 3: this profile has a save; op 14: a new
//                                                 profile, whose next screen is New Game's
//                                                 DG_Difficulty, so it stops there)
//   DG_YesNo shown ("load the saved data?") -> A (YES is the default)
//   a gameplay map loads                 -> done
//
// Anything else, or a step that does not come in time, ends it ("gave up") with nothing more
// pressed, so the worst case is the main menu: a corrupt save is accepted by YES, the game then
// loads nothing and stays on the menu. It never starts unless the setting is on, a save file
// exists, and Shift or BACK is not held, and the player pressing anything cancels it.

#pragma once

#include <cstdint>
#include <string_view>

namespace eatlead::resume {

// One pad's state, as the pad filter sees it (the walk's own presses go in after the filters).
struct PadSample {
  uint16_t buttons = 0;
  uint8_t left_trigger = 0;
  uint8_t right_trigger = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};

// The player doing something: a new button press (not BACK, which is the bypass), a stick pushed
// past a quarter, or a trigger pulled past the XInput threshold. Sticks and triggers count as they
// cross (a resting stick's noise never does; one held from before does not repeat). A stick push
// on the load prompt moves its cursor to NO, so it must stop the walk like a button
// (notes/review-flow.md RL1).
inline bool IsPlayerInput(const PadSample& previous, const PadSample& now) {
  constexpr uint16_t kBack = 0x0020;
  constexpr int kStick = 32767 / 4;
  constexpr int kTrigger = 30;
  auto pushed = [](int x, int y) { return x * x + y * y > kStick * kStick; };
  auto active = [&](const PadSample& p) {
    return (pushed(p.lx, p.ly) ? 1 : 0) | (pushed(p.rx, p.ry) ? 2 : 0) |
           (p.left_trigger > kTrigger ? 4 : 0) | (p.right_trigger > kTrigger ? 8 : 0);
  };
  const uint16_t pressed = static_cast<uint16_t>(now.buttons & ~previous.buttons & ~kBack);
  return pressed != 0 || (active(now) & ~active(previous)) != 0;
}

enum class Step : uint8_t {
  kOff,          // not running (setting off, no save, bypassed, finished, gave up, cancelled)
  kWaitTitle,    // for the title screen
  kWaitMenu,     // START pressed, for DG_MainMenu
  kWaitProfile,  // A pressed on the first item, for save ops 13 and 3
  kWaitYesNo,    // A pressed again, for DG_YesNo
  kWaitLoad,     // YES pressed, for a gameplay map
};

class ResumeFlow {
 public:
  static constexpr uint16_t kButtonStart = 0x0010;
  static constexpr uint16_t kButtonBack = 0x0020;
  static constexpr uint16_t kButtonA = 0x1000;

  // Time on each screen before pressing (it ignores presses while it animates in).
  static constexpr int64_t kSettleMs = 1500;
  // START is pressed again this often while the title is still up, at most kStartTries times.
  static constexpr int64_t kStartRetryMs = 3000;
  static constexpr int kStartTries = 3;
  static constexpr int64_t kTitleTimeoutMs = 60000;  // boot to title
  static constexpr int64_t kStepTimeoutMs = 8000;    // each menu step
  static constexpr int64_t kLoadTimeoutMs = 15000;   // YES to the map opening

  // At title launch; TakeLog says why it does not run.
  void Start(bool enabled, bool save_on_disk, int64_t now) {
    if (!enabled) {
      End("off");
      return;
    }
    if (!save_on_disk) {
      End("no save file, staying on the menu");
      return;
    }
    Set(Step::kWaitTitle, now, "waiting for the title screen");
  }

  // Shift (keyboard) or BACK (any pad) held: before START is pressed it bypasses resume.
  void OnBypassHeld() {
    if (step_ == Step::kWaitTitle) {
      End("bypassed (Shift or BACK held at start-up)");
    }
  }

  // The player pressed something (not one of ours): they take over.
  void OnPlayerInput() {
    if (step_ != Step::kOff && step_ != Step::kWaitTitle) {
      End("cancelled: the player pressed a button");
    } else if (step_ == Step::kWaitTitle) {
      End("cancelled: a button was pressed before the title");
    }
  }

  void OnDialog(std::string_view text, int64_t now) {
    switch (step_) {
      case Step::kWaitMenu:
        if (Has(text, "DG_MainMenu")) {
          Set(Step::kWaitProfile, now, "main menu up", kButtonA, kSettleMs);
          ops_ = 0;
        }
        return;
      case Step::kWaitProfile:
        // The brief "checking the storage device" card is part of this step.
        if (!Has(text, "DG_MemCardWait") && !Has(text, "DG_AutosaveMessage")) {
          GiveUp("gave up: an unexpected dialog after the first item, staying where it is");
        }
        return;
      case Step::kWaitYesNo:
        if (Has(text, "DG_YesNo")) {
          Set(Step::kWaitLoad, now, "the load prompt is up, choosing YES", kButtonA, kSettleMs);
          load_started_ = false;
        } else if (!Has(text, "DG_MemCardWait")) {
          GiveUp("gave up: not the load prompt, staying where it is");
        }
        return;
      case Step::kWaitLoad:
        // The game shows the prompt again as YES is taken, then the storage card and the loading
        // screen. Anything else, also while the prompt settles before YES, ends it: YES would
        // land on that dialog instead.
        if (!Has(text, "LoadScreen") && !Has(text, "DG_YesNo") && !Has(text, "DG_MemCardWait")) {
          GiveUp(pressed_ ? "gave up: a dialog other than the loading screen after YES, staying "
                            "where it is"
                          : "gave up: another dialog over the load prompt, staying where it is");
        }
        return;
      default:
        return;
    }
  }

  void OnSaveOp(int op, int64_t now) {
    if (step_ == Step::kWaitLoad && pressed_ && op == 6) {
      load_started_ = true;  // YES was taken: the save is being read
      return;
    }
    if (step_ != Step::kWaitProfile) {
      return;
    }
    if (!pressed_) {
      // Before our A: the game acted on the menu without us.
      GiveUp("gave up: a save op before the walk pressed anything on the menu, staying there");
      return;
    }
    if (op == 13 && ops_ == 0) {
      ops_ = 1;
    } else if (op == 3 && ops_ == 1) {
      Set(Step::kWaitYesNo, now, "the profile has a save", kButtonA, kSettleMs);
    } else {
      GiveUp(op == 14 ? "gave up: a new profile (save op 14), staying on the menu"
                      : "gave up: an unexpected save op, staying on the menu");
    }
  }

  // A map file opening. Only after YES does it finish the walk.
  void OnMap(std::string_view map, bool front_end) {
    if (step_ == Step::kWaitLoad && pressed_ && !front_end && !map.empty()) {
      End("resumed: the saved game is loading");
    }
  }

  // Every frame. `title_up`: the front end map is loaded and the game is paused (the title holds
  // the front end). Returns the buttons to press now (0: none).
  uint16_t Tick(int64_t now, bool title_up) {
    switch (step_) {
      case Step::kOff:
        return 0;
      case Step::kWaitTitle:
        if (title_up) {
          if (title_since_ < 0) {
            title_since_ = now;
          } else if (now - title_since_ >= kSettleMs) {
            Set(Step::kWaitMenu, now, "title up, pressing START", kButtonStart, 0);
            start_tries_ = 0;
          }
        } else {
          title_since_ = -1;
          if (now - since_ > kTitleTimeoutMs) {
            End("gave up: no title screen");
          }
        }
        break;
      case Step::kWaitMenu:
        // START again while the title still holds the game, a few times.
        if (pressed_ && title_up && now - pressed_at_ >= kStartRetryMs) {
          if (++start_tries_ >= kStartTries) {
            End("gave up: the title did not take START");
            return 0;
          }
          pending_ = kButtonStart;
          press_at_ = now;
          pressed_ = false;
        }
        break;
      default:
        break;
    }
    if (step_ == Step::kOff) {
      return 0;
    }
    if (!pressed_ && pending_ != 0 && now >= press_at_) {
      pressed_ = true;
      pressed_at_ = now;
      const uint16_t press = pending_;
      pending_ = 0;
      return press;
    }
    const int64_t timeout = step_ == Step::kWaitLoad ? kLoadTimeoutMs : kStepTimeoutMs;
    if (pressed_ && step_ != Step::kWaitTitle && now - pressed_at_ > timeout) {
      End(step_ != Step::kWaitLoad ? "gave up: the menu did not answer in time"
          : load_started_ ? "gave up: no map loaded after YES (a damaged save?), staying on the menu"
                          : "gave up: the prompt closed without loading (NO?), staying on the menu");
    }
    return 0;
  }

  Step step() const { return step_; }
  bool Running() const { return step_ != Step::kOff; }

  // The reason for the last change, once; nullptr when nothing changed since the last call.
  const char* TakeLog() {
    const char* why = log_;
    log_ = nullptr;
    return why;
  }

 private:
  static bool Has(std::string_view text, std::string_view what) {
    return text.find(what) != std::string_view::npos;
  }

  // A step waits `delay` after it starts, then presses `press` once.
  void Set(Step step, int64_t now, const char* why, uint16_t press = 0, int64_t delay = 0) {
    step_ = step;
    since_ = now;
    log_ = why;
    pending_ = press;
    press_at_ = now + delay;
    pressed_ = false;
    title_since_ = -1;
  }

  void GiveUp(const char* why) { End(why); }

  void End(const char* why) {
    step_ = Step::kOff;
    pending_ = 0;
    log_ = why;
  }

  Step step_ = Step::kOff;
  int64_t since_ = 0;
  const char* log_ = nullptr;
  uint16_t pending_ = 0;
  int64_t press_at_ = 0;
  bool pressed_ = false;
  int64_t pressed_at_ = 0;
  int64_t title_since_ = -1;
  int start_tries_ = 0;
  int ops_ = 0;
  bool load_started_ = false;  // op 6 after YES
};

}  // namespace eatlead::resume
