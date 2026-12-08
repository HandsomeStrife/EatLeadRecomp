// Tests for port/src/eatlead_resume_logic.h (resume where you left off). Header only, no SDK.
// port/tests/run_unit_tests.sh builds and runs it.

#include "eatlead_resume_logic.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace eatlead::resume;

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  }
}

constexpr uint16_t kStart = ResumeFlow::kButtonStart;
constexpr uint16_t kA = ResumeFlow::kButtonA;

// The game, a frame every 16 ms; records what the flow pressed and when.
struct Boot {
  ResumeFlow f;
  int64_t now = 0;
  bool title_up = false;
  std::vector<std::pair<int64_t, uint16_t>> presses;
  std::vector<std::string> logs;

  explicit Boot(bool enabled = true, bool save = true) {
    f.Start(enabled, save, now);
    Take();
  }
  void Take() {
    if (const char* why = f.TakeLog()) {
      logs.emplace_back(why);
    }
  }
  void Run(int64_t ms) {
    for (int64_t t = 0; t < ms; t += 16) {
      now += 16;
      if (const uint16_t b = f.Tick(now, title_up)) {
        presses.emplace_back(now, b);
      }
      Take();
    }
  }
  void Dialog(const char* text) {
    f.OnDialog(text, now);
    Take();
  }
  void Op(int op) {
    f.OnSaveOp(op, now);
    Take();
  }
  void Map(const char* map, bool front_end = false) {
    f.OnMap(map, front_end);
    Take();
  }
  uint16_t Last() const { return presses.empty() ? 0 : presses.back().second; }
  bool Logged(const char* what) const {
    for (const std::string& l : logs) {
      if (l.find(what) != std::string::npos) return true;
    }
    return false;
  }
  // Boot to the title and through START and the main menu.
  void ToMenu() {
    Run(2000);
    title_up = true;
    Run(1600);  // the title settles, START
    title_up = false;  // START taken: the game unpauses
    Run(500);
    Dialog("FullscreenUI.Show( DG_AutosaveMessage, 1 handler ");
    Dialog("CurrentUI.Show( DG_MainMenu ");
    Run(1600);  // the menu settles, A on the first item
  }
};

// The logging pass's order: title START, main menu A, ops 13 and 3, A, DG_YesNo, A, map.
void TestResumes() {
  Boot b;
  Check(b.f.step() == Step::kWaitTitle, "waits for the title");
  b.Run(10000);
  Check(b.presses.empty(), "nothing pressed before the title");
  b.ToMenu();
  Check(b.presses.size() == 2 && b.presses[0].second == kStart && b.presses[1].second == kA,
        "START at the title, A on the main menu");
  Check(b.presses.size() == 2 && b.presses[0].first >= 12000 + ResumeFlow::kSettleMs,
        "START only once the title has settled");
  b.Dialog("FullscreenUI.Show( DG_MemCardWait, ");
  b.Op(13);
  b.Op(3);
  b.Run(1000);
  Check(b.presses.size() == 2, "no A before the menu settles after the save check");
  b.Run(600);
  Check(b.presses.size() == 3 && b.Last() == kA, "A again once the profile has a save");
  b.Run(300);
  b.Dialog("FullscreenUI.Show( DG_YesNo, 2 handlers ");
  b.Run(1600);
  Check(b.presses.size() == 4 && b.Last() == kA, "YES on the load prompt");
  b.Dialog("FullscreenUI.Show( DG_YesNo, 2 handlers ");  // the game shows it again on YES
  b.Op(6);
  b.Op(1);
  b.Dialog("<Initiator>.Show( DG_LoadScreen_M0, 1 handler, ");
  b.Map("maps\\342be9db1b25fc10.map");
  Check(!b.f.Running() && b.Logged("resumed"), "the saved map loading ends it: resumed");
  b.Run(20000);
  Check(b.presses.size() == 4, "nothing pressed after it ends");
}

void TestOffOrNoSave() {
  Boot off(false, true);
  off.title_up = true;
  off.Run(20000);
  Check(off.presses.empty() && !off.f.Running(), "setting off: nothing pressed");
  Boot none(true, false);
  none.title_up = true;
  none.Run(20000);
  Check(none.presses.empty() && none.Logged("no save file"), "no save file: nothing pressed");
}

void TestBypassAndCancel() {
  Boot shift;
  shift.Run(1000);
  shift.f.OnBypassHeld();
  shift.Take();
  shift.title_up = true;
  shift.Run(20000);
  Check(shift.presses.empty() && shift.Logged("bypassed"), "Shift / BACK at boot: nothing pressed");

  Boot player;
  player.ToMenu();
  player.f.OnPlayerInput();  // the player presses something on the main menu
  player.Take();
  player.Dialog("FullscreenUI.Show( DG_MemCardWait, ");
  player.Op(13);
  player.Op(3);
  player.Run(20000);
  Check(player.presses.size() == 2 && player.Logged("cancelled"),
        "the player pressing a button takes over: nothing more pressed");

  Boot late;
  late.ToMenu();
  late.f.OnBypassHeld();  // BACK after START is just input, handled as the player's
  late.Take();
  Check(late.f.Running(), "BACK only bypasses before START");
}

// review: a fresh profile's first item is New Game: after op 14 its next A would open the
// difficulty screen, so it must stop there.
void TestNewProfileStops() {
  Boot b;
  b.ToMenu();
  b.Dialog("FullscreenUI.Show( DG_MemCardWait, ");
  b.Op(13);
  b.Op(14);
  b.Run(20000);
  Check(b.presses.size() == 2 && !b.f.Running() && b.Logged("new profile"),
        "a new profile (op 14): no second A, it stops on the menu");
}

// A damaged save: YES is taken, ops 6 and 1 run, and no map ever loads.
void TestDamagedSaveStaysOnMenu() {
  Boot b;
  b.ToMenu();
  b.Op(13);
  b.Op(3);
  b.Run(1600);
  b.Dialog("FullscreenUI.Show( DG_YesNo, 2 handlers ");
  b.Run(1600);
  b.Op(6);
  b.Op(1);
  b.Run(ResumeFlow::kLoadTimeoutMs - 1000);
  Check(b.f.Running(), "after YES it waits for the map");
  b.Run(2000);
  Check(!b.f.Running() && b.Logged("no map loaded"), "no map after YES: gives up");
  b.Run(30000);
  Check(b.presses.size() == 4, "and presses nothing more (the player is on the menu)");
  b.Map("maps\\342be9db1b25fc10.map");
  Check(!b.f.Running(), "a map loading later does not restart it");
}

void TestUnexpectedScreens() {
  Boot yes_no_missing;
  yes_no_missing.ToMenu();
  yes_no_missing.Op(13);
  yes_no_missing.Op(3);
  yes_no_missing.Run(1600);
  yes_no_missing.Dialog("<Initiator>.Show( DG_Difficulty, ");
  yes_no_missing.Run(20000);
  Check(yes_no_missing.presses.size() == 3 && !yes_no_missing.f.Running(),
        "the difficulty screen instead of the load prompt: nothing more pressed");

  Boot after_first;  // a screen other than the storage check after A on the first item
  after_first.ToMenu();
  after_first.Dialog("<Initiator>.Show( DG_Difficulty, ");
  after_first.Op(13);
  after_first.Op(3);
  after_first.Run(20000);
  Check(after_first.presses.size() == 2 && !after_first.f.Running(),
        "an unexpected screen after the first A: nothing more pressed");

  Boot error_after_yes;
  error_after_yes.ToMenu();
  error_after_yes.Op(13);
  error_after_yes.Op(3);
  error_after_yes.Run(1600);
  error_after_yes.Dialog("FullscreenUI.Show( DG_YesNo, 2 handlers ");
  error_after_yes.Run(1600);
  error_after_yes.Dialog("FullscreenUI.Show( DG_ErrorMessage ");
  error_after_yes.Run(20000);
  Check(error_after_yes.presses.size() == 4 && !error_after_yes.f.Running(),
        "a dialog after YES that is not the loading screen: gives up");

  Boot op_order;
  op_order.ToMenu();
  op_order.Op(3);  // op 3 without op 13 first
  op_order.Run(20000);
  Check(op_order.presses.size() == 2 && !op_order.f.Running(), "save ops out of order: gives up");

  Boot front_end;
  front_end.ToMenu();
  front_end.Op(13);
  front_end.Op(3);
  front_end.Run(1600);
  front_end.Dialog("FullscreenUI.Show( DG_YesNo, 2 handlers ");
  front_end.Run(1600);
  front_end.Map("maps\\ce314ea5f3f1f99e.map", true);
  Check(front_end.f.Running(), "the front end map reloading is not a resume");

  Boot early_map;
  early_map.ToMenu();
  early_map.Op(13);
  early_map.Op(3);
  early_map.Run(1600);
  early_map.Dialog("FullscreenUI.Show( DG_YesNo, 2 handlers ");
  early_map.Run(500);  // still settling, YES not pressed yet
  early_map.Map("maps\\342be9db1b25fc10.map");
  Check(early_map.f.Running(), "a map before YES is pressed does not count");
}

// notes/review-flow.md RL1: sticks and triggers are the player's input too.
void TestPlayerInput() {
  PadSample rest, a, back, stick_small, stick_push, lt_light, lt_pull;
  a.buttons = 0x1000;
  back.buttons = 0x0020;
  stick_small.lx = 6000;  // noise, a light touch
  stick_push.lx = 26000;  // pushed: the prompt's cursor moves
  lt_light.left_trigger = 20;
  lt_pull.left_trigger = 200;
  Check(IsPlayerInput(rest, a), "a button press is the player's");
  Check(!IsPlayerInput(a, a), "a held button does not repeat");
  Check(!IsPlayerInput(rest, back), "BACK is the bypass, not a cancel");
  Check(IsPlayerInput(rest, stick_push), "a stick pushed past a quarter is the player's");
  Check(!IsPlayerInput(rest, stick_small), "a resting stick's noise is not");
  Check(!IsPlayerInput(stick_push, stick_push), "a stick held from before does not repeat");
  Check(!IsPlayerInput(stick_push, rest), "letting the stick go is not");
  PadSample right_stick;
  right_stick.ry = -26000;
  Check(IsPlayerInput(rest, right_stick), "the right stick too");
  Check(IsPlayerInput(rest, lt_pull), "a trigger pulled past the threshold is the player's");
  Check(!IsPlayerInput(rest, lt_light), "a trigger resting below it is not");
}

// Boot to the main menu showing, START pressed, the first A not pressed yet.
void ToMenuShown(Boot& b) {
  b.Run(2000);
  b.title_up = true;
  b.Run(1600);
  b.title_up = false;
  b.Run(500);
  b.Dialog("CurrentUI.Show( DG_MainMenu ");
}

// notes/review-flow.md RL2: the guards that survived mutation (M9, M15, M20) and the load
// prompt's settle.
void TestBeforePresses() {
  Boot early_ops;  // M9: save ops on the main menu before the walk's A
  ToMenuShown(early_ops);
  early_ops.Run(500);  // settling, A not pressed yet
  early_ops.Op(13);
  early_ops.Op(3);
  early_ops.Run(20000);
  Check(early_ops.presses.size() == 1 && !early_ops.f.Running() &&
            early_ops.Logged("before the walk pressed"),
        "save ops before the walk's A: it gives up and presses nothing on the menu");

  Boot settle;  // M15: the first A waits for the main menu to settle
  ToMenuShown(settle);
  settle.Run(ResumeFlow::kSettleMs - 200);
  Check(settle.presses.size() == 1, "no A while the main menu settles");
  settle.Run(400);
  Check(settle.presses.size() == 2 && settle.Last() == kA, "A once it has settled");

  Boot before_title;  // M20: a press before the title cancels
  before_title.Run(3000);
  before_title.f.OnPlayerInput();
  before_title.Take();
  before_title.title_up = true;
  before_title.Run(20000);
  Check(before_title.presses.empty() && before_title.Logged("before the title"),
        "a press before the title: nothing is pressed");

  Boot over_prompt;  // a dialog over the load prompt before YES: YES would land on it
  over_prompt.ToMenu();
  over_prompt.Op(13);
  over_prompt.Op(3);
  over_prompt.Run(1600);
  over_prompt.Dialog("FullscreenUI.Show( DG_YesNo, 2 handlers ");
  over_prompt.Run(500);
  over_prompt.Dialog("FullscreenUI.Show( DG_SystemUIHandler ");
  over_prompt.Run(20000);
  Check(over_prompt.presses.size() == 3 && !over_prompt.f.Running(),
        "another dialog while the prompt settles: no YES");

  Boot no_load;  // RL1's case: the prompt closed without loading (NO), not a damaged save
  no_load.ToMenu();
  no_load.Op(13);
  no_load.Op(3);
  no_load.Run(1600);
  no_load.Dialog("FullscreenUI.Show( DG_YesNo, 2 handlers ");
  no_load.Run(1600);
  no_load.Run(ResumeFlow::kLoadTimeoutMs + 1000);
  Check(no_load.Logged("closed without loading") && !no_load.Logged("damaged"),
        "no op 6 after YES: logged as the prompt closing, not as a damaged save");
}

void TestTimeouts() {
  Boot no_title;
  no_title.Run(ResumeFlow::kTitleTimeoutMs + 1000);
  Check(!no_title.f.Running() && no_title.presses.empty(), "no title: gives up, nothing pressed");

  Boot start_lost;  // the title keeps the game paused: START again, at most three times
  start_lost.Run(2000);
  start_lost.title_up = true;
  start_lost.Run(20000);
  int starts = 0;
  for (const auto& p : start_lost.presses) starts += p.second == kStart;
  Check(starts == ResumeFlow::kStartTries, "START is retried while the title holds the game");
  Check(!start_lost.f.Running() && start_lost.Logged("did not take START"),
        "and given up after a few tries");

  Boot no_menu;
  no_menu.Run(2000);
  no_menu.title_up = true;
  no_menu.Run(1600);
  no_menu.title_up = false;
  no_menu.Run(ResumeFlow::kStepTimeoutMs + 1000);
  Check(!no_menu.f.Running() && no_menu.presses.size() == 1, "no main menu after START: gives up");
}

}  // namespace

int main() {
  TestResumes();
  TestOffOrNoSave();
  TestBypassAndCancel();
  TestNewProfileStops();
  TestDamagedSaveStaysOnMenu();
  TestUnexpectedScreens();
  TestTimeouts();
  TestPlayerInput();
  TestBeforePresses();
  if (g_failures == 0) {
    std::printf("resume_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
