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
  bool auto_skip = false;
  Scene scene = Scene::kCutscene;
  uint64_t handle = 1;           // the running cinematic
  bool player_control = false;   // the gameplay camera runs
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
      m.OnWorldTick(now, enabled, paused, scene);
    }
    for (int i = 0; i < polls_per_frame; ++i) {
      PollInputs in;
      in.enabled = enabled;
      in.auto_skip = auto_skip;
      in.scene = scene;
      in.handle = scene == Scene::kNone ? 0 : handle;
      in.retail_skippable = retail_skippable;
      in.movie_playing = movie;
      in.player_control = player_control;
      in.buttons = buttons;
      last = m.OnPadPoll(now, in);
      if (last.inject & kB) {
        ++b_polls;
      }
    }
    forced = forced || m.ForceSkip(enabled, scene);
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
// tick stalling and the pause either latched, modal or (a cutscene that does not pause, START once)
// absent: without Y, the gates are never forced and B is never pressed.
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
          // A second START where the game opens no pause menu skips by design (TestStartWithoutPause).
          g.Frame(i == 6 && pause_kind != 2 ? kStart : i == 9 ? kA : i == 11 ? kB : 0);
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
  Check(g.m.ForceSkip(true, Scene::kCutscene), "a pending skip forces CinematicSkip's gates");
  Check(!g.m.ForceSkip(false, Scene::kCutscene), "but never with the setting off");
  g.m.OnSkipStarted(g.now);
  Check(g.m.state() == SkipState::kIdle, "the skip starting returns to idle");
  Check(!g.m.ForceSkip(true, Scene::kCutscene), "and closes the gates again");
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
  Check(g.m.state() == SkipState::kIdle && !g.m.ForceSkip(true, Scene::kCutscene),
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
    Check(g.m.ForceSkip(true, Scene::kCutscene), "slow game: the skip is still pending 4 s later");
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
  g.scene = Scene::kNone;  // the cutscene ends before CinematicSkip ran
  g.Run(1000);
  g.scene = Scene::kCutscene;  // the next cutscene
  g.Run(1000);
  Check(!g.m.ForceSkip(true, Scene::kCutscene), "stalled pad: a pending skip does not carry into the next cutscene");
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
  Check(g.m.ForceSkip(true, Scene::kCutscene), "fast poller: the pending skip still has its 3 s");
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
    Check(g.m.ForceSkip(true, Scene::kCutscene), "polls before Y: the skip is still pending on the slow machine");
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
  g.scene = Scene::kNone;
  g.paused = false;
  const int b_before = g.b_polls;
  g.Run(500);
  Check(g.m.state() == SkipState::kIdle, "a cutscene ending clears the request");
  Check(g.b_polls == b_before, "and drops the B press");
  g.scene = Scene::kCutscene;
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


// ---- Playtest round 2: one rule for "is this a skippable cutscene?" (Classify) ----

constexpr uint32_t kCineMode = kLevelInCinematic | kLevelCinematicSkips;  // a cutscene's level flags

SceneInputs Cine(uint64_t handle, uint32_t flags = kCineMode) {
  SceneInputs in;
  in.cinematic = true;
  in.handle = handle;
  in.level_flags = flags;
  return in;
}

void TestClassify() {
  Check(Classify(SceneInputs{}) == Scene::kNone, "no cine manager: no scene");
  Check(Classify(Cine(0x7377C48CA2624CAF)) == Scene::kCutscene,
        "level 1's opening (Cine_JR1_Intro, flags 0xF001 seen headless) is a cutscene");
  Check(Classify(Cine(0x1, 0xF001)) == Scene::kCutscene, "the flags seen in level 1's opening");
  Check(Classify(Cine(0x1, kLevelChained)) == Scene::kCutscene, "a queued cinematic follows");

  // QTEs, by the list: every entry, whatever the flags.
  for (uint64_t qte : kQteCinematics) {
    Check(Classify(Cine(qte)) == Scene::kQte, "a listed QTE is a QTE");
    Check(IsQteCinematic(qte), "the list answers for its own entries");
  }
  Check(std::size(kQteCinematics) == 10, "ten QTEs in the game");
  Check(!IsQteCinematic(0) && !IsQteCinematic(0x7377C48CA2624CAF), "others are not QTEs");
  // QTEs, by the boss-melee prompt shown during an unlisted cinematic.
  SceneInputs prompt = Cine(0x1234);
  prompt.qte_prompt = true;
  Check(Classify(prompt) == Scene::kQte, "the boss-melee prompt makes it a QTE");
  prompt.gameplay_camera = true;
  Check(Classify(prompt) == Scene::kQte, "a QTE stays a QTE with the gameplay camera");

  // Background: the player keeps control, or the game's own skip cannot run.
  SceneInputs talk = Cine(0xCE191E6D528AAFCA);
  talk.gameplay_camera = true;
  Check(Classify(talk) == Scene::kBackground, "dialogue with the gameplay camera running");
  Check(Classify(Cine(0x1, 0x0001)) == Scene::kBackground, "level not in cinematic mode");
  Check(Classify(Cine(0x1, kLevelCinematicSkips | 0x1)) == Scene::kBackground,
        "0x4000 alone (left set after a cutscene, seen headless) is not cinematic mode");
  Check(Classify(Cine(0x1, kLevelInCinematic)) == Scene::kBackground,
        "a cinematic whose skip byte is off cannot be skipped by the game");
  Check(Classify(Cine(0x1, kCineMode | kLevelLoading)) == Scene::kBackground, "loading");
  Check(Classify(Cine(0x1, kCineMode | kLevelSkipping)) == Scene::kBackground,
        "the fast-forward already runs");
  Check(Classify(Cine(0x1, kCineMode | 0x40)) == Scene::kCutscene,
        "the pause flag does not change what the cinematic is");
}

// Item 5: background dialogue never prompts and is never skipped.
void TestBackgroundNeverPromptsOrSkips() {
  for (Scene scene : {Scene::kBackground, Scene::kQte}) {
    Game g;
    g.scene = scene;
    bool shown = false;
    g.Run(500);
    shown = shown || g.last.show_prompt;
    g.Press(kStart);
    g.paused = true;
    g.Run(300);
    shown = shown || g.last.show_prompt;
    g.Press(kY);
    g.Run(64);
    g.paused = false;
    g.Run(3000);
    g.Press(kStart);
    g.Run(1000);
    g.Press(kStart);
    g.Run(2000);
    shown = shown || g.last.show_prompt;
    Check(!shown, scene == Scene::kQte ? "QTE: no prompt" : "background: no prompt");
    Check(!g.forced && g.b_polls == 0 && g.m.state() == SkipState::kIdle,
          scene == Scene::kQte ? "QTE: never skipped" : "background: never skipped");

    Game a;  // auto-skip on: still nothing
    a.scene = scene;
    a.auto_skip = true;
    a.Run(5000);
    Check(!a.forced && a.m.state() == SkipState::kIdle,
          scene == Scene::kQte ? "QTE: auto-skip leaves it" : "background: auto-skip leaves it");
  }
}

// Item 3: a QTE is never skipped, even with a skip pending when it starts, and the retail START
// skip is blocked in it.
void TestQteGuards() {
  Game g;
  g.Run(500);
  YToPending(g);
  Check(g.m.state() == SkipState::kSkipPending, "QTE guard: pending");
  Check(!g.m.ForceSkip(true, Scene::kQte), "a pending skip never forces CinematicSkip in a QTE");
  Check(!g.m.ForceSkip(true, Scene::kBackground), "nor in background dialogue");
  g.scene = Scene::kQte;
  g.handle = 2;
  g.Frame();
  Check(g.m.state() == SkipState::kIdle, "a QTE starting drops the pending skip");
  Check(SkipMachine::BlockSkip(true, Scene::kQte), "the retail skip is blocked in a QTE");
  Check(!SkipMachine::BlockSkip(false, Scene::kQte), "but not with the feature off");
  Check(!SkipMachine::BlockSkip(true, Scene::kCutscene), "and never in a cutscene");
}

// Skips a cutscene the way the game does: CinematicSkip passed its gates, the fast-forward runs
// (the level's skipping flag makes the scene background) until the cinematic is gone.
void Skipped(Game& g) {
  g.m.OnSkipStarted(g.now);
  g.scene = Scene::kBackground;
  g.Run(100);
  g.scene = Scene::kNone;
  g.Run(100);
}

// Item 1: one skip skips the chain, up to the point the player has control.
void TestChainSkipsWhatFollows() {
  Game g;
  g.Run(500);
  YToPending(g);
  Skipped(g);
  Check(g.m.chain(), "a skip arms the chain");
  g.scene = Scene::kCutscene;  // the next cutscene of the chain
  g.handle = 2;
  g.Frame();
  Check(g.m.state() == SkipState::kSkipPending, "the next cutscene is skipped without input");
  Check(g.m.WaiveMinimum(true, Scene::kCutscene), "with CinematicSkip's 1.5 s minimum waived");
  Check(!g.last.show_prompt, "and no prompt");
  Skipped(g);
  g.scene = Scene::kCutscene;  // and the one after, straight after it (no gap)
  g.handle = 3;
  g.Frame();
  Check(g.m.state() == SkipState::kSkipPending, "a third cutscene in the chain too");
  g.m.OnSkipStarted(g.now);
  g.handle = 4;  // the next starts with no frame of anything else in between
  g.Frame();
  Check(g.m.state() == SkipState::kSkipPending, "a cutscene that follows with no gap is skipped too");
  Skipped(g);

  // The player has control: the chain ends, the next cutscene plays with its prompt.
  g.player_control = true;
  g.Run(SkipMachine::kChainControlMs + 100);
  Check(!g.m.chain(), "control ends the chain");
  g.player_control = false;
  g.scene = Scene::kCutscene;
  g.handle = 5;
  g.forced = false;
  g.Run(300);
  Check(g.m.state() == SkipState::kIdle && !g.forced,
        "a cutscene after control plays");
  Check(g.last.show_prompt && g.last.prompt == Prompt::kPauseThenY, "with its prompt");
}

// The chain does not end on a moment of gameplay camera between two cutscenes.
void TestChainSurvivesShortControl() {
  Game g;
  g.Run(500);
  YToPending(g);
  Skipped(g);
  g.player_control = true;
  g.Run(SkipMachine::kChainControlMs - 200);
  g.player_control = false;
  g.scene = Scene::kCutscene;
  g.handle = 2;
  g.Frame();
  Check(g.m.state() == SkipState::kSkipPending, "a short camera blip keeps the chain");
}

void TestChainEnds() {
  struct Case {
    const char* what;
    void (*end)(Game&);
  };
  const Case cases[] = {
      {"a QTE ends the chain", [](Game& g) { g.scene = Scene::kQte; g.handle = 9; g.Run(100); g.scene = Scene::kNone; g.Run(100); }},
      {"a movie ends the chain", [](Game& g) { g.movie = true; g.Run(200); g.movie = false; }},
      {"a pause outside a cutscene (a popup) ends the chain", [](Game& g) { g.paused = true; g.Run(200); g.Press(kA); g.paused = false; }},
      {"no cutscene for a while ends the chain", [](Game& g) { g.Run(SkipMachine::kChainGapMs + 100); }},
      {"turning the setting off ends the chain", [](Game& g) { g.enabled = false; g.Run(100); g.enabled = true; }},
      {"a map load ends the chain", [](Game& g) { g.m.OnMapLoad(); g.Run(100); }},
  };
  for (const Case& c : cases) {
    Game g;
    g.Run(500);
    YToPending(g);
    Skipped(g);
    c.end(g);
    Check(!g.m.chain(), c.what);
    g.scene = Scene::kCutscene;
    g.handle = 2;
    g.forced = false;
    g.Run(3000);
    Check(!g.forced && g.m.state() == SkipState::kIdle, c.what);
  }
}

// A QTE in the middle of a chain is played, and so is what follows it.
void TestChainStopsAtQte() {
  Game g;
  g.Run(500);
  YToPending(g);
  Skipped(g);
  g.scene = Scene::kQte;
  g.handle = 9;
  g.forced = false;
  g.Run(2000);
  Check(!g.forced && g.m.state() == SkipState::kIdle, "the QTE is not skipped");
  g.handle = 10;
  g.scene = Scene::kCutscene;
  g.Run(2000);
  Check(!g.forced && g.m.state() == SkipState::kIdle, "nor the cutscene after it");
}

// Item 2: auto-skip skips every cutscene, and so every chain, without input or prompt.
void TestAutoSkip() {
  Game g;
  g.auto_skip = true;
  g.Frame();
  Check(g.m.state() == SkipState::kSkipPending, "auto-skip: pending as the cutscene starts");
  Check(g.m.WaiveMinimum(true, Scene::kCutscene), "auto-skip: minimum waived");
  Check(!g.last.show_prompt, "auto-skip: no prompt");
  Skipped(g);
  g.player_control = true;  // gameplay, then another cutscene much later
  g.Run(20000);
  g.player_control = false;
  g.scene = Scene::kCutscene;
  g.handle = 2;
  g.Frame();
  Check(g.m.state() == SkipState::kSkipPending, "auto-skip: every cutscene");

  // A cutscene CinematicSkip never takes is tried once, not every 3 s.
  Game stuck;
  stuck.auto_skip = true;
  stuck.Run(SkipMachine::kSkipPendingTimeoutMs + 500);
  Check(stuck.m.state() == SkipState::kIdle, "auto-skip: gives up on a cutscene that never skips");
  stuck.Run(10000);
  Check(stuck.m.state() == SkipState::kIdle, "auto-skip: and does not retry it");

  Game off;  // off (the default): nothing without input
  off.Run(5000);
  Check(!off.forced && off.m.state() == SkipState::kIdle, "auto-skip off: nothing skips by itself");
}

// Item 4: where START opens no pause menu, the prompt says START skips, and the next START does.
void TestStartWithoutPause() {
  Game g;
  g.Run(500);
  g.Press(kStart);  // the game ignores it: no pause
  g.Run(SkipMachine::kPauseRefusedMs + 200);
  Check(g.m.pause_refused(), "START with no pause menu is noticed");
  Check(g.m.state() == SkipState::kIdle && !g.forced, "the first START alone does not skip");
  Check(g.last.show_prompt && g.last.prompt == Prompt::kStartSkips, "the prompt says START skips");
  g.Press(kStart);
  Check(g.m.state() == SkipState::kSkipPending, "the next START asks for the skip");
  Check(g.m.ForceSkip(true, Scene::kCutscene) && !g.m.WaiveMinimum(true, Scene::kCutscene),
        "with CinematicSkip's own minimum");
  Check(std::string(g.m.SkipKind()) == "START, no pause menu", "logged as START");

  // The game paused on the second START after all (its pause was off only for a fade): Y is the
  // way, the START request is dropped.
  Game fade;
  fade.Run(500);
  fade.Press(kStart);
  fade.Run(SkipMachine::kPauseRefusedMs + 200);
  fade.Press(kStart);
  fade.paused = true;
  fade.Frame();
  Check(fade.m.state() == SkipState::kIdle, "a START that paused after all drops the request");
  fade.Run(3000);
  fade.paused = false;
  fade.forced = false;
  fade.Run(3000);
  Check(!fade.forced, "and nothing fires when the menu closes");

  // A START that pauses (latched or modal) is never taken as refused.
  for (int kind = 0; kind < 2; ++kind) {
    Game p;
    p.Run(500);
    p.Frame(kStart);
    if (kind == 0) p.paused = true; else p.ticking = false;
    p.Frame(0);
    p.Run(2000);
    Check(!p.m.pause_refused(), kind == 0 ? "a latched pause is not refused" : "a modal pause is not refused");
    p.Press(kStart);  // closes the menu
    if (kind == 0) p.paused = false; else p.ticking = true;
    p.Run(2000);
    Check(!p.m.pause_refused() && !p.forced, "closing the menu with START is not refused either");
  }

  // A slow machine (frames of 400 ms): the game pauses on the third tick after START. Time alone
  // (800 ms by the second tick) is not a refusal; it also takes the ticks.
  Game slow;
  slow.Run(500);
  slow.step = 400;
  slow.Frame(kStart);
  slow.Frame();
  slow.Frame();
  slow.paused = true;
  slow.Run(2000);
  Check(!slow.m.pause_refused(), "slow machine: a pause on the third tick is not a refusal");

  // The pause flag stops the watch in the world tick too (the pad may not be read in the menu).
  Game stalled;
  stalled.Run(500);
  stalled.Frame(kStart);
  stalled.polls_per_frame = 0;
  stalled.paused = true;
  stalled.Run(2000);
  stalled.paused = false;
  stalled.Run(1000);
  Check(!stalled.m.pause_refused(), "a latched pause stops the watch without pad reads");

  // START right after the pause menu closed: the game ignores it for a moment, which is no refusal.
  Game after;
  after.Run(500);
  after.Press(kStart);
  after.paused = true;
  after.Run(1000);
  after.Press(kB);
  after.paused = false;
  after.Run(150);
  after.Press(kStart);  // ignored by the game
  after.Run(1500);
  Check(!after.m.pause_refused(), "START just after the menu closed is no refusal");
  after.Press(kStart);  // and this one would open the menu: it must not skip
  Check(after.m.state() == SkipState::kIdle, "so the next START does not skip");

  // A hitch after START (no world tick) is not a refusal.
  Game h;
  h.Run(500);
  h.Press(kStart);
  h.ticking = false;
  h.Run(400);
  h.ticking = true;
  h.Run(50);
  Check(!h.m.pause_refused(), "a hitch is not a refusal");

  // The verdict is per cutscene.
  Game n;
  n.Run(500);
  n.Press(kStart);
  n.Run(SkipMachine::kPauseRefusedMs + 200);
  n.handle = 2;
  n.Run(500);
  Check(!n.m.pause_refused(), "the next cutscene starts without the verdict");
  n.Press(kStart);
  n.Frame();
  Check(n.m.state() == SkipState::kIdle, "and its first START does not skip");

  // Retail-skippable cutscenes skip on START already: no watch.
  Game r;
  r.retail_skippable = true;
  r.Run(500);
  r.Press(kStart);
  r.Run(1000);
  Check(!r.m.pause_refused(), "retail-skippable: START is the game's own skip");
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
  TestClassify();
  TestBackgroundNeverPromptsOrSkips();
  TestQteGuards();
  TestChainSkipsWhatFollows();
  TestChainSurvivesShortControl();
  TestChainEnds();
  TestChainStopsAtQte();
  TestAutoSkip();
  TestStartWithoutPause();
  if (g_failures == 0) {
    std::printf("cutscenes_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
