// Tests for port/src/eatlead_cutscenes_logic.h. Header only, no SDK:
//   c++ -std=c++20 -I port/src port/tests/cutscenes_logic_test.cpp -o cutscenes_logic_test
//   ./cutscenes_logic_test
// (port/tests/run_unit_tests.sh does both.)
// test-sources: eatlead_strings.cpp

#include "eatlead_cutscenes_logic.h"

#include <cstdio>
#include <initializer_list>
#include <iterator>
#include <string>

using namespace eatlead::cutscenes;
using eatlead::IsComplete;
using eatlead::Lang;

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  }
}

constexpr uint16_t kStart = SkipMachine::kButtonStart;
constexpr uint16_t kY = SkipMachine::kButtonY;
constexpr uint16_t kB = SkipMachine::kButtonB;
constexpr uint16_t kA = 0x1000;

// Drives the machine like the game does: a world tick and a pad poll every 16 ms.
struct Game {
  SkipMachine m;
  int64_t now = 1000;
  bool enabled = true;
  bool in_cutscene = true;
  bool retail_skippable = false;
  bool movie = false;
  bool paused = false;
  bool ticking = true;  // false: a modal menu loop or a hitch, the world tick does not run
  int b_polls = 0;      // polls that carried an injected B
  bool forced = false;  // ForceSkip was true on some frame
  PollResult last;

  int64_t step = 16;     // ms a frame takes; a loaded machine makes it long and uneven
  int polls_per_frame = 1;  // pad polls a frame: 0 is a stalled pad, more is a fast poller

  void Frame(uint16_t buttons = 0) {
    now += step;
    if (ticking) {
      m.OnWorldTick(now, enabled, paused, in_cutscene);
    }
    for (int i = 0; i < polls_per_frame; ++i) {
      last = m.OnPadPoll(now, enabled, in_cutscene, retail_skippable, movie, buttons);
      if (last.inject & kB) {
        ++b_polls;
      }
    }
    forced = forced || m.ForceSkip(enabled);
  }
  void Run(int64_t ms, uint16_t buttons = 0) {
    for (int64_t t = 0; t < ms; t += step) {
      Frame(buttons);
    }
  }
  void Press(uint16_t buttons) {
    Frame(buttons);
    Frame(0);
  }
};

// The review's S1 mutation: START with no Y request must never open CinematicSkip's gates.
void TestStartAloneNeverSkips() {
  Game g;
  g.Run(500);
  g.Press(kStart);  // the game opens its pause menu
  g.paused = true;
  g.Run(3000);
  g.Press(kStart);  // and closes it again
  g.paused = false;
  g.Run(5000);
  Check(!g.forced, "START alone never forces the skip (latched pause)");
  Check(g.b_polls == 0, "START alone never presses B");
  Check(g.m.state() == SkipState::kIdle, "START alone stays idle");

  Game modal;  // the same with a modal menu loop: the world tick stops while the menu shows
  modal.Run(500);
  modal.Press(kStart);
  modal.ticking = false;
  modal.Run(3000);
  modal.Press(kStart);
  modal.ticking = true;
  modal.Run(5000);
  Check(!modal.forced, "START alone never forces the skip (modal pause)");
  Check(modal.b_polls == 0, "START alone never presses B (modal pause)");
}

// notes/bugs.md "Flaky under load: skips run D": can a slow frame make START count as a skip?
// START (held, tapped, pressed twice) on a machine whose frames take 16 ms to 1.2 s, with the world
// tick stalling and the pause either latched, modal or (a cutscene that does not pause) absent:
// without Y, the gates are never forced and B is never pressed.
void TestSlowFramesNeverSkipWithoutY() {
  const int64_t steps[] = {16, 120, 400, 520, 700, 1200};
  int cases = 0;
  for (int pause_kind = 0; pause_kind < 3; ++pause_kind) {  // latched, modal, no pause
    for (int64_t step : steps) {
      for (int hold : {1, 3, 12}) {  // START held for this many (slow) frames
        Game g;
        g.Run(500);
        g.step = step;
        for (int i = 0; i < hold; ++i) {
          g.Frame(kStart);
        }
        if (pause_kind == 0) g.paused = true;
        if (pause_kind == 1) g.ticking = false;
        // Uneven frames, other buttons (not Y), a second START, for about 8 s of game time.
        for (int i = 0; g.now < 12000; ++i) {
          g.step = steps[(i * 7 + hold) % std::size(steps)];
          g.ticking = pause_kind == 1 ? (i % 5 == 4) : (i % 3 != 2);  // the world tick stalls
          g.Frame(i == 6 ? kStart : i == 9 ? kA : i == 11 ? kB : 0);
        }
        g.paused = false;
        g.ticking = true;
        g.step = 16;
        g.Run(4000);
        ++cases;
        if (g.forced || g.b_polls != 0 || g.m.state() != SkipState::kIdle) {
          std::printf("FAIL: slow frames: pause kind %d, frame %lld ms, START held %d frames: "
                      "forced %d, B polls %d, state %d\n",
                      pause_kind, static_cast<long long>(step), hold, g.forced, g.b_polls,
                      static_cast<int>(g.m.state()));
          ++g_failures;
        }
      }
    }
  }
  Check(cases == 54, "slow frames: every case ran");
}

void TestYInPauseSkips() {
  Game g;
  g.Run(500);
  g.Press(kStart);
  g.paused = true;
  g.Run(500);
  Check(g.last.show_prompt && g.last.prompt == Prompt::kYInPause, "the pause menu shows the Y prompt");
  g.Press(kY);
  Check(g.m.state() == SkipState::kClosingMenu, "Y in the pause menu starts closing it");
  g.Run(100);
  Check(g.b_polls == SkipMachine::kCloseMenuPolls, "B is pressed for exactly the close polls");
  Check(!g.forced, "nothing is forced while the menu is still open");
  g.paused = false;  // the menu closed
  g.Frame();
  Check(g.m.state() == SkipState::kSkipPending, "the skip is pending once the game runs again");
  Check(g.m.ForceSkip(true), "a pending skip forces CinematicSkip's gates");
  Check(!g.m.ForceSkip(false), "but never with the setting off");
  g.m.OnSkipStarted(g.now);
  Check(g.m.state() == SkipState::kIdle, "the skip starting returns to idle");
  Check(!g.m.ForceSkip(true), "and closes the gates again");
}

void TestYInModalPauseSkips() {
  Game g;
  g.Run(500);
  g.Press(kStart);
  g.ticking = false;  // modal pause menu
  g.Run(700);
  g.Press(kY);
  Check(g.m.state() == SkipState::kClosingMenu, "Y works in a modal pause menu right after START");
  g.Run(64);
  g.ticking = true;
  g.Frame();
  Check(g.m.state() == SkipState::kSkipPending, "and the skip is pending when the world ticks again");
}

void TestYWithoutPauseDoesNothing() {
  Game g;
  g.Run(500);
  g.Press(kY);
  g.Run(3000);
  Check(g.m.state() == SkipState::kIdle && !g.forced && g.b_polls == 0,
        "Y outside the pause menu does nothing");
}

// S4: Y during a streaming hitch (no world tick, no START) must not skip.
void TestYDuringHitchDoesNothing() {
  Game g;
  g.Run(500);
  g.ticking = false;  // hitch
  g.Run(800);
  g.Press(kY);
  g.ticking = true;
  g.Run(3000);
  Check(g.m.state() == SkipState::kIdle && !g.forced && g.b_polls == 0,
        "Y during a hitch does nothing");

  Game old_start;  // START long before the hitch does not count either
  old_start.Run(500);
  old_start.Press(kStart);
  old_start.Run(1000);
  old_start.ticking = false;
  old_start.Run(800);
  old_start.Press(kY);
  old_start.ticking = true;
  old_start.Run(3000);
  Check(!old_start.forced && old_start.b_polls == 0, "an old START does not make a hitch a pause");
}

// S2: the menu did not close; a late unpause must not fire the skip.
void TestStaleCloseTimesOut() {
  Game g;
  g.Run(500);
  g.Press(kStart);
  g.ticking = false;  // modal menu, and our B does not close it
  g.Run(500);
  g.Press(kY);
  g.Run(SkipMachine::kCloseMenuTimeoutMs + 500);
  Check(g.m.state() == SkipState::kIdle, "a menu that does not close times out in the pad poll");
  g.Run(60000);  // the player sits in the menu, then resumes
  g.ticking = true;
  g.Run(3000);
  Check(!g.forced, "resuming much later does not skip");

  Game latched;  // same with the latched pause flag: timeout before the unpause transition
  latched.Run(500);
  latched.Press(kStart);
  latched.paused = true;
  latched.Run(300);
  latched.Press(kY);
  latched.Run(SkipMachine::kCloseMenuTimeoutMs + 500);
  latched.paused = false;
  latched.Run(3000);
  Check(!latched.forced, "a timed-out request never turns pending on unpause");
}

void TestPendingTimesOut() {
  Game g;
  g.Run(500);
  g.Press(kStart);
  g.paused = true;
  g.Run(300);
  g.Press(kY);
  g.Run(64);
  g.paused = false;
  g.Frame();
  Check(g.m.state() == SkipState::kSkipPending, "pending");
  g.Run(SkipMachine::kSkipPendingTimeoutMs + 100);
  Check(g.m.state() == SkipState::kIdle && !g.m.ForceSkip(true),
        "a skip that never starts gives up");
}

// Under load (4 frames a second) the menu takes 3 s of wall time to close and CinematicSkip 4 s to
// run its gates: Y must still skip. The timeouts count the game's pad polls as well as the clock
// (seen headless with the game starved: "pause menu did not close, gave up", then no skip).
void TestSlowGameKeepsYSkip() {
  for (bool modal : {false, true}) {
    Game g;
    g.Run(500);
    g.step = 250;
    g.Press(kStart);
    if (modal) g.ticking = false; else g.paused = true;
    g.Run(1000);
    g.Press(kY);
    g.Run(3000);  // the menu is still closing
    Check(g.m.state() == SkipState::kClosingMenu,
          modal ? "slow game: still closing the modal menu after 3 s" : "slow game: still closing the menu after 3 s");
    if (modal) g.ticking = true; else g.paused = false;
    g.Frame();
    Check(g.m.state() == SkipState::kSkipPending, "slow game: the menu closed, the skip is pending");
    g.Run(4000);  // CinematicSkip's own minimum, in slow game time
    Check(g.m.ForceSkip(true), "slow game: the skip is still pending 4 s later");
    g.m.OnSkipStarted(g.now);
    Check(g.forced && g.m.state() == SkipState::kIdle, "slow game: Y skipped");

    // Still bounded in game time: a menu that never closes is given up after its polls.
    Game stale;
    stale.Run(500);
    stale.step = 250;
    stale.Press(kStart);
    if (modal) stale.ticking = false; else stale.paused = true;
    stale.Run(1000);
    stale.Press(kY);
    stale.Run(250 * (SkipMachine::kCloseMenuTimeoutPolls + 4));
    Check(stale.m.state() == SkipState::kIdle, "slow game: a menu that never closes is still given up");
  }
}

// Y in the pause menu, the menu closed: a skip is pending in the current cutscene.
void YToPending(Game& g) {
  g.Press(kStart);
  g.paused = true;
  g.Run(300);
  g.Press(kY);
  g.Run(64);
  g.paused = false;
  g.Frame();
}

// review-flow.md F1 (mutation G7): with the pad not read, the timeouts cannot run (they need pad
// polls), so only the world tick's "cutscene ended" check stops a pending skip from carrying into
// the next cutscene and skipping it without Y.
void TestPendingDroppedAtCutsceneEndWithoutPolls() {
  Game g;
  g.Run(500);
  YToPending(g);
  Check(g.m.state() == SkipState::kSkipPending, "stalled pad: pending");
  g.polls_per_frame = 0;  // the pad is not read: world ticks only
  g.Run(2000);
  g.in_cutscene = false;  // the cutscene ends before CinematicSkip ran
  g.Run(1000);
  g.in_cutscene = true;  // the next cutscene
  g.Run(1000);
  Check(!g.m.ForceSkip(true), "stalled pad: a pending skip does not carry into the next cutscene");
  g.polls_per_frame = 1;  // pad reads resume
  g.forced = false;
  g.Run(4000);
  Check(!g.forced && g.m.state() == SkipState::kIdle,
        "stalled pad: the next cutscene is never forced once the pad is read again");
}

// review-flow.md F2 (mutations G2, G4): the timeouts need their time *and* their polls. A game
// that polls the pad 4 times a frame reaches the poll counts in a quarter of the time; the menu and
// the pending skip must still get their full 2 s and 3 s.
void TestFastPollerKeepsFullTimeouts() {
  Game g;
  g.polls_per_frame = 4;
  g.Run(500);
  g.Press(kStart);
  g.paused = true;
  g.Run(300);
  g.Press(kY);
  g.Run(1500);  // 375 polls: past 120, but only 1.5 s
  Check(g.m.state() == SkipState::kClosingMenu, "fast poller: the menu still has its 2 s");
  g.paused = false;
  g.Frame();
  Check(g.m.state() == SkipState::kSkipPending, "fast poller: pending");
  g.Run(2500);  // 625 polls: past 180, but only 2.5 s
  Check(g.m.ForceSkip(true), "fast poller: the pending skip still has its 3 s");
  g.Run(1000);
  Check(g.m.state() == SkipState::kIdle, "fast poller: and gives up after them");
}

// review-flow.md F2 (mutation G5): the poll count starts at the state change. Polls from before Y
// (a long cutscene at full speed) must not count, or a slow machine is back to wall-clock
// timeouts and loses the Y skip.
void TestPollsBeforeYDoNotCount() {
  for (bool modal : {false, true}) {
    Game g;
    g.Run(10000);  // 625 polls at full speed, all before Y
    g.step = 250;
    g.Press(kStart);
    if (modal) g.ticking = false; else g.paused = true;
    g.Run(1000);
    g.Press(kY);
    g.Run(3000);  // slow: 12 polls in 3 s
    Check(g.m.state() == SkipState::kClosingMenu,
          modal ? "polls before Y: the modal menu is still closing" : "polls before Y: the menu is still closing");
    if (modal) g.ticking = true; else g.paused = false;
    g.Frame();
    g.Run(4000);
    Check(g.m.ForceSkip(true), "polls before Y: the skip is still pending on the slow machine");
  }
}

// S3: the setting turned off mid-request must not leave anything armed.
void TestSettingOffResets() {
  for (bool pending : {false, true}) {
    Game g;
    g.Run(500);
    g.Press(kStart);
    g.paused = true;
    g.Run(300);
    g.Press(kY);  // ClosingMenu, B polls armed
    if (pending) {
      g.Run(64);
      g.paused = false;
      g.Frame();  // SkipPending
    }
    g.enabled = false;
    g.Frame();
    Check(g.m.state() == SkipState::kIdle, "turning the setting off returns to idle");
    const int b_before = g.b_polls;
    g.enabled = true;
    g.forced = false;
    g.paused = false;
    g.Run(3000);
    Check(!g.forced, "turning it back on does not fire the old request");
    Check(g.b_polls == b_before, "and presses no leftover B");
  }
}

// S3 in a modal pause menu: only the pad poll runs while the setting is off.
void TestSettingOffInModalMenu() {
  Game g;
  g.Run(500);
  g.Press(kStart);
  g.ticking = false;  // modal pause menu
  g.Run(600);
  g.Frame(kY);  // ClosingMenu, B polls armed but not sent yet
  g.enabled = false;
  g.Run(100);
  Check(g.m.state() == SkipState::kIdle, "setting off in a modal menu returns to idle");
  const int b_before = g.b_polls;
  g.enabled = true;
  g.forced = false;
  g.ticking = true;
  g.Run(3000);
  Check(!g.forced, "turning it back on after a modal menu fires nothing");
  Check(g.b_polls == b_before, "and presses no leftover B after a modal menu");
}

void TestCutsceneEndClears() {
  Game g;
  g.Run(500);
  g.Press(kStart);
  g.paused = true;
  g.Run(300);
  g.Frame(kY);  // armed, B not yet sent
  g.in_cutscene = false;
  g.paused = false;
  const int b_before = g.b_polls;
  g.Run(500);
  Check(g.m.state() == SkipState::kIdle, "a cutscene ending clears the request");
  Check(g.b_polls == b_before, "and drops the B press");
  g.in_cutscene = true;
  g.Run(3000);
  Check(!g.forced, "the next cutscene starts clean");
}

// S6: no "START, then Y" hint once the skip runs.
void TestNoHintDuringSkip() {
  Game g;
  g.Run(500);
  Check(g.last.show_prompt && g.last.prompt == Prompt::kPauseThenY,
        "a cutscene starts with the START-then-Y hint");
  g.Press(kStart);
  g.paused = true;
  g.Run(300);
  g.Press(kY);
  g.Run(64);
  g.paused = false;
  g.Frame();
  g.m.OnSkipStarted(g.now);
  bool shown = false;
  for (int i = 0; i < 300; ++i) {
    g.Frame(i % 20 == 0 ? kA : 0);
    shown = shown || g.last.show_prompt;
  }
  Check(!shown, "no hint while the skipped cutscene fast-forwards, even on presses");

  Game h;
  h.Run(500);
  h.Press(kStart);
  h.paused = true;
  h.Run(300);
  h.Press(kY);
  h.Frame();
  Check(!h.last.show_prompt, "no prompt while the request is in flight");
}

void TestRetailSkippableHint() {
  Game g;
  g.retail_skippable = true;
  g.Run(100);
  Check(g.last.show_prompt && g.last.prompt == Prompt::kStartSkips,
        "content-skippable cutscenes hint at START");
}

void TestMovieIgnored() {
  Game g;
  g.movie = true;
  g.Run(500);
  g.Press(kStart);
  g.paused = true;
  g.Press(kY);
  g.Run(1000);
  Check(g.m.state() == SkipState::kIdle && g.b_polls == 0, "movies are left to PlayMovie");
}

// The prompt names the buttons the player has: pad letters on a pad, bound keys on keyboard and
// mouse (Dan, v0.1.0-playtest.1: "press Y to skip" while Y was Q), in every language.
void TestPromptNamesThePlayersButtons() {
  const PromptKeys pad;
  Check(PromptText(Prompt::kYInPause, Lang::kEnglish, pad) == "Y  Skip cutscene", "pad: Y in pause");
  Check(PromptText(Prompt::kPauseThenY, Lang::kEnglish, pad) == "START, then Y  Skip cutscene",
        "pad: START, then Y");
  Check(PromptText(Prompt::kStartSkips, Lang::kEnglish, pad) == "START  Skip cutscene", "pad: START");
  Check(PromptText(Prompt::kMovieSkip, Lang::kEnglish, pad) == "A / START  Skip", "pad: movie");
  Check(PromptText(Prompt::kNone, Lang::kEnglish, pad).empty(), "no prompt, no text");

  const PromptKeys keys{"Space", "Esc", "Q"};
  Check(PromptText(Prompt::kYInPause, Lang::kEnglish, keys) == "Q  Skip cutscene", "keys: Q in pause");
  Check(PromptText(Prompt::kPauseThenY, Lang::kEnglish, keys) == "Esc, then Q  Skip cutscene",
        "keys: Esc, then Q");
  Check(PromptText(Prompt::kStartSkips, Lang::kEnglish, keys) == "Esc  Skip cutscene", "keys: Esc");
  Check(PromptText(Prompt::kMovieSkip, Lang::kEnglish, keys) == "Space / Esc  Skip", "keys: movie");

  Check(PromptText(Prompt::kYInPause, Lang::kFrench, keys) == "Q  Passer la cinématique", "French");
  Check(PromptText(Prompt::kPauseThenY, Lang::kGerman, keys) == "Esc, dann Q  Zwischensequenz überspringen",
        "German");
  Check(PromptText(Prompt::kMovieSkip, Lang::kSpanish, keys) == "Space / Esc  Saltar", "Spanish");
  for (const char* key : {"prompt.skip_cutscene", "prompt.skip", "prompt.then"}) {
    Check(IsComplete(key), key);
  }
  for (int lang = 0; lang < static_cast<int>(Lang::kCount); ++lang) {
    for (Prompt prompt : {Prompt::kPauseThenY, Prompt::kYInPause, Prompt::kStartSkips, Prompt::kMovieSkip}) {
      const std::string text = PromptText(prompt, static_cast<Lang>(lang), keys);
      Check(text.find('{') == std::string::npos, "every placeholder is filled");
      Check(text.find("Y ") == std::string::npos && text.find("START") == std::string::npos &&
                text.find("A /") == std::string::npos,
            "keyboard prompts name no pad button");
    }
  }
}

}  // namespace

int main() {
  TestStartAloneNeverSkips();
  TestSlowFramesNeverSkipWithoutY();
  TestYInPauseSkips();
  TestYInModalPauseSkips();
  TestYWithoutPauseDoesNothing();
  TestYDuringHitchDoesNothing();
  TestStaleCloseTimesOut();
  TestSlowGameKeepsYSkip();
  TestPendingDroppedAtCutsceneEndWithoutPolls();
  TestFastPollerKeepsFullTimeouts();
  TestPollsBeforeYDoNotCount();
  TestPendingTimesOut();
  TestSettingOffResets();
  TestSettingOffInModalMenu();
  TestCutsceneEndClears();
  TestNoHintDuringSkip();
  TestRetailSkippableHint();
  TestMovieIgnored();
  TestPromptNamesThePlayersButtons();
  if (g_failures == 0) {
    std::printf("cutscenes_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
