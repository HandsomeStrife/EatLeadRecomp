// Tests for port/src/eatlead_focus_logic.h. Header only, no SDK (port/tests/run_unit_tests.sh).

#include "eatlead_focus_logic.h"

#include <cstdio>

using namespace eatlead::focus;

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  }
}

PauseInputs Gameplay() {
  PauseInputs in;
  in.in_level = true;
  in.world_ticking = true;
  in.gameplay_camera = true;
  return in;
}

void TestWhyNot() {
  Check(WhyNotPause(Gameplay()) == nullptr, "plain gameplay pauses");

  PauseInputs in = Gameplay();
  in.in_level = false;
  Check(WhyNotPause(in) != nullptr, "the front end never gets START");
  in = Gameplay();
  in.world_ticking = false;
  Check(WhyNotPause(in) != nullptr, "loading or a modal menu loop never gets START");
  in = Gameplay();
  in.paused = true;
  Check(WhyNotPause(in) != nullptr, "an already paused game never gets START (it would unpause)");
  in = Gameplay();
  in.movie = true;
  Check(WhyNotPause(in) != nullptr, "a movie never gets START (it would skip)");

  // Review F2: a screen with no player camera (death, mission end) gives START its own meaning.
  in = Gameplay();
  in.gameplay_camera = false;
  Check(WhyNotPause(in) != nullptr, "no player camera, no START");

  in = Gameplay();
  in.gameplay_camera = false;
  in.cutscene = true;
  Check(WhyNotPause(in) == nullptr, "a cutscene START can't skip pauses, without the player camera");
  in.cutscene_skippable = true;
  Check(WhyNotPause(in) != nullptr, "a cutscene START would skip never gets START");
}

void TestPending() {
  FocusPause f;
  PauseInputs busy = Gameplay();
  busy.paused = true;
  auto r = f.OnFrame(false, true, busy);
  Check(r.event == FocusPause::Event::kLostPending && !r.press_start, "focus lost while busy waits");
  r = f.OnFrame(false, true, busy);
  Check(!r.press_start && f.pending(), "still waiting");
  r = f.OnFrame(false, true, Gameplay());
  Check(r.press_start && !f.pending(), "presses START once it is safe");
  r = f.OnFrame(false, true, Gameplay());
  Check(!r.press_start, "only once");

  FocusPause g;
  g.OnFrame(false, true, busy);
  r = g.OnFrame(true, true, Gameplay());
  Check(r.event == FocusPause::Event::kGained && !r.press_start && !g.pending(),
        "focus back before it was safe: nothing pressed");

  FocusPause off;
  r = off.OnFrame(false, false, Gameplay());
  Check(r.event == FocusPause::Event::kLost && !r.press_start, "setting off: no pause");

  FocusPause again;
  again.OnFrame(false, true, Gameplay());
  again.OnFrame(true, true, Gameplay());
  r = again.OnFrame(false, true, Gameplay());
  Check(r.press_start, "every new focus loss pauses again");
}

}  // namespace

int main() {
  TestWhyNot();
  TestPending();
  if (g_failures == 0) {
    std::printf("focus_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
