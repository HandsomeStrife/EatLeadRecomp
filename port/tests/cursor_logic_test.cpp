// Tests for port/src/eatlead_cursor_logic.h. Header only, no SDK (port/tests/run_unit_tests.sh).

#include "eatlead_cursor_logic.h"

#include <cstdio>

using namespace eatlead::cursor;

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  }
}

void TestStartsShown() {
  Rule rule;
  Check(rule.Visible(), "before any input the pointer shows, as the SDK left it");
  Check(rule.HiddenBy() == Cause::kNone, "and nothing hid it");
  Check(!rule.OnPointer(100, 100), "moving a shown pointer changes nothing");
  Check(!rule.OnMouseButton(), "nor does a click");
  Check(rule.Visible(), "still shown");
}

void TestPadHides() {
  Rule rule;
  Check(rule.OnPad(), "the controller hides the pointer (the playtest bug)");
  Check(!rule.Visible(), "hidden");
  Check(rule.HiddenBy() == Cause::kPad, "by the controller");
  Check(!rule.OnPad(), "more pad input is no change");
  Check(!rule.Visible(), "still hidden");
}

void TestKeyHides() {
  Rule rule;
  Check(rule.OnKey(), "a key hides the pointer");
  Check(!rule.Visible() && rule.HiddenBy() == Cause::kKeyboard, "hidden by the keyboard");
  Check(!rule.OnPad(), "then the pad: still hidden, no change");
  Check(rule.HiddenBy() == Cause::kPad, "the cause follows the last device");
}

void TestMouseShowsAgain() {
  Rule rule;
  rule.OnPad();
  Check(!rule.OnPointer(500, 300), "the first motion after hiding only sets where the pointer is");
  Check(!rule.Visible(), "still hidden");
  Check(!rule.OnPointer(501, 301), "two pixels away: a desk bump, no change");
  Check(!rule.OnPointer(498, 300), "nor two pixels the other way");
  Check(!rule.Visible(), "still hidden after small bumps");
  Check(rule.OnPointer(504, 300), "four pixels from where it hid: the mouse is used, shown");
  Check(rule.Visible() && rule.HiddenBy() == Cause::kNone, "shown");
}

void TestDiagonalTravel() {
  Rule rule;
  rule.OnKey();
  rule.OnPointer(10, 10);
  Check(rule.OnPointer(12, 12), "two across and two down is four pixels of travel: shown");
}

void TestSlowMotionAddsUp() {
  // A slow hand gives one-pixel events: measured from the anchor, not per event.
  Rule rule;
  rule.OnPad();
  rule.OnPointer(0, 0);
  for (int x = 1; x <= 3; ++x) {
    Check(!rule.OnPointer(static_cast<float>(x), 0), "one pixel at a time, under four: hidden");
  }
  Check(rule.OnPointer(4, 0), "the fourth pixel shows it");
}

void TestClickAndWheelShow() {
  Rule rule;
  rule.OnPad();
  Check(rule.OnMouseButton(), "a mouse button (or the wheel) shows it at once");
  Check(rule.Visible(), "shown");
}

void TestWindowMovesAreNotMotion() {
  // Desktop positions: fullscreen on and off moves the window under a still pointer, and the
  // motion events that follow carry the same desktop position.
  Rule rule;
  rule.OnPad();
  rule.OnPointer(640, 360);
  Check(!rule.OnPointer(640, 360), "same desktop position after a window change: stays hidden");
  Check(!rule.Visible(), "hidden");
}

void TestAnchorResetsOnEachHide() {
  Rule rule;
  rule.OnPad();
  rule.OnPointer(0, 0);
  rule.OnPointer(100, 0);  // shown
  rule.OnKey();            // hidden again where the pointer now is
  Check(!rule.OnPointer(0, 0), "the first motion after the new hide sets a new anchor");
  Check(!rule.Visible(), "even far from the old one");
  Check(!rule.OnPointer(2, 0), "and travel counts from there");
  Check(rule.OnPointer(5, 0), "shown after four pixels from the new anchor");

  // A pad press while hidden starts the measuring again too.
  Rule again;
  again.OnPad();
  again.OnPointer(0, 0);
  again.OnPointer(3, 0);
  again.OnPad();
  Check(!again.OnPointer(6, 0), "pad again: the next motion only anchors");
  Check(!again.Visible(), "hidden");
}

void TestDecide() {
  // Hidden by the rule: hide whenever SDL shows it, whatever the mode.
  Check(Decide(false, false, true, false) == Action::kHide, "rule hides, SDL shows: hide");
  Check(Decide(false, false, true, true) == Action::kHide, "in mouse look too");
  Check(Decide(false, false, false, false) == Action::kNone, "already hidden: nothing");
  // Shown by the rule: only on the change, never in mouse look, never on a later check.
  Check(Decide(true, true, false, false) == Action::kShow, "mouse used, SDL hidden: show");
  Check(Decide(true, true, false, true) == Action::kNone,
        "mouse look keeps the pointer captured and hidden");
  Check(Decide(true, false, false, false) == Action::kNone,
        "a later check leaves the SDK's idle timeout hiding it");
  Check(Decide(true, true, true, false) == Action::kNone, "already shown: nothing");
}

void TestPadUseCountsChangesOnly() {
  PadUse pad;
  Check(!pad.Update(0, 0, 0, 0, 0, 0, 0), "the first reading only sets where the pad rests");
  Check(!pad.Update(0, 0, 0, 0, 0, 0, 0), "a pad at rest is not a use");
  Check(pad.Update(0x10, 0, 0, 0, 0, 0, 0), "a button pressed is a use");
  Check(!pad.Update(0x10, 0, 0, 0, 0, 0, 0), "held on the next poll: not again");
  Check(!pad.Update(0, 0, 0, 0, 0, 0, 0), "released: not a use");
  Check(pad.Update(0x10, 0, 0, 0, 0, 0, 0), "pressed again: a use");
  Check(pad.Update(0x30, 0, 0, 0, 0, 0, 0), "a second button while the first is held: a use");
}

void TestPadUseStuckAtRest() {
  // The review's finding: a drifting stick, a trigger that doesn't return, a held button.
  PadUse drift;
  drift.Update(0, 0, 0, 0, 0, 0, 0);
  Check(drift.Update(0, 0, 0, 12000, 0, 0, 0), "a stick that drifts out past a tenth counts once");
  for (int i = 0; i < 50; ++i) {
    Check(!drift.Update(0, 0, 0, 12000 + (i % 7) * 300, 0, 0, 0),
          "then its noise at the same place doesn't, poll after poll");
  }
  Check(drift.Update(0, 0, 0, 12000, 0, 32767, 0), "the other stick moved: a use");

  PadUse trigger;
  trigger.Update(0, 0, 0, 0, 0, 0, 0);
  Check(trigger.Update(0, 0, 255, 0, 0, 0, 0), "a trigger pulled is a use");
  for (int i = 0; i < 50; ++i) {
    Check(!trigger.Update(0, 0, 255, 0, 0, 0, 0), "a trigger left down is not, poll after poll");
  }
  Check(!trigger.Update(0, 0, 240, 0, 0, 0, 0), "under 30 of travel: not a use");
  Check(trigger.Update(0, 0, 0, 0, 0, 0, 0), "let go: it moved, a use");

  PadUse at_start;
  Check(!at_start.Update(0x10, 200, 0, 20000, 0, 0, 0),
        "a pad already off rest at its first reading doesn't hide the pointer at start");
  Check(!at_start.Update(0x10, 200, 0, 20000, 0, 0, 0), "nor later while it stays there");
}

void TestPadUseSlowStick() {
  // Measured from where it last counted, not per poll: a slow push adds up.
  PadUse pad;
  pad.Update(0, 0, 0, 0, 0, 0, 0);
  int moved = 0;
  for (int x = 0; x <= 8000; x += 200) {
    moved += pad.Update(0, 0, 0, 0, x, 0, 0) ? 1 : 0;
  }
  Check(moved >= 2, "a slow push of the stick counts as it goes");
}

}  // namespace

int main() {
  TestStartsShown();
  TestPadHides();
  TestKeyHides();
  TestMouseShowsAgain();
  TestDiagonalTravel();
  TestSlowMotionAddsUp();
  TestClickAndWheelShow();
  TestWindowMovesAreNotMotion();
  TestAnchorResetsOnEachHide();
  TestDecide();
  TestPadUseCountsChangesOnly();
  TestPadUseStuckAtRest();
  TestPadUseSlowStick();
  if (g_failures == 0) {
    std::printf("cursor_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
