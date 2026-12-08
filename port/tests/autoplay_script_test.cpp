// Tests for port/src/eatlead_autoplay_script.{h,cpp}: parsing and the runner, with a fake backend
// and a fake clock. Run with port/tests/run_unit_tests.sh.
// test-sources: eatlead_autoplay_script.cpp

#include "eatlead_autoplay_script.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace eatlead::autoplay;

namespace {

template <typename... Args>
std::string Text(const char* format, Args... args) {
  char buffer[512];
  std::snprintf(buffer, sizeof(buffer), format, args...);
  return buffer;
}

int g_failures = 0;

void Check(bool ok, const std::string& what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what.c_str());
    ++g_failures;
  }
}

// Records every call with the fake time it happened at.
class FakeBackend final : public Backend {
 public:
  void SetPad(const PadState& pad) override {
    pad_ = pad;
    Event(Text("pad %04X lt%d rt%d l(%d,%d) r(%d,%d)", pad.buttons, pad.left_trigger,
               pad.right_trigger, pad.lx, pad.ly, pad.rx, pad.ry));
  }
  void Key(const std::string& key, bool down) override {
    Event(Text("key %s %s", key.c_str(), down ? "down" : "up"));
  }
  void MouseMove(double dx, double dy) override {
    mouse_x += dx;
    mouse_y += dy;
    ++mouse_events;
  }
  void MouseButton(const std::string& button, bool down) override {
    Event(Text("mouse %s %s", button.c_str(), down ? "down" : "up"));
  }
  bool Screenshot(const std::string& name) override {
    Event("screenshot " + name);
    return screenshot_ok;
  }
  void Marker(const std::string& text) override { Event("marker " + text); }
  bool WaitForLog(const std::string& regex, std::chrono::milliseconds timeout) override {
    Event(Text("wait_for %s %lld", regex.c_str(), static_cast<long long>(timeout.count())));
    if (!log_matches) {
      now_ += timeout;
    }
    return log_matches;
  }
  bool Sleep(std::chrono::milliseconds d) override {
    now_ += d;
    return !stop_at.count() || now_ < stop_at;
  }
  bool Stopping() override { return stop_at.count() && now_ >= stop_at; }
  // The game reads the pad every poll_ms.
  uint64_t PadPolls() override { return static_cast<uint64_t>(now_.count() / poll_ms); }
  bool WaitPadPolls(uint64_t count) override {
    if (PadPolls() < count) {
      now_ = std::chrono::milliseconds(static_cast<int64_t>(count) * poll_ms);
    }
    return true;
  }
  int64_t poll_ms = 1;
  bool SetSetting(const std::string& name, const std::string& value) override {
    Event("set " + name + "=" + value);
    return name != "no_such_setting";
  }
  void Quit() override { Event("quit"); }
  void Log(const std::string& text) override { Event("log " + text); }

  std::vector<std::string> events;
  double mouse_x = 0.0, mouse_y = 0.0;
  int mouse_events = 0;
  bool screenshot_ok = true;
  bool log_matches = true;
  std::chrono::milliseconds stop_at{0};
  std::chrono::milliseconds Now() const { return now_; }
  PadState pad_;

 private:
  void Event(const std::string& text) {
    events.push_back(Text("%lld %s", static_cast<long long>(now_.count()), text.c_str()));
  }
  std::chrono::milliseconds now_{0};
};

bool Has(const FakeBackend& b, const std::string& event) {
  for (const std::string& e : b.events) {
    if (e == event) {
      return true;
    }
  }
  return false;
}

void TestParse() {
  const ParseResult ok = Parse(
      "# boot\n"
      "wait 2.5\n"
      "press A\n"
      "press start 0.3\n"
      "hold LT\n"
      "release lt\n"
      "release all\n"
      "stick L 0 1 2\n"
      "key Space\n"
      "key W 1.5\n"
      "mousemove 100 -20 0.5\n"
      "click LMB\n"
      "screenshot main_menu-1\n"
      "marker   reached the menu  \n"
      "wait_for eatlead_glyphs: button sheet at [0-9A-F]+ 30\n"
      "\n"
      "quit");
  Check(ok.errors.empty(), "a valid script parses");
  Check(ok.commands.size() == 15, Text("15 commands, got %zu", ok.commands.size()));
  if (ok.commands.size() == 15) {
    Check(ok.commands[0].op == Command::Op::kWait && ok.commands[0].seconds == 2.5, "wait");
    Check(ok.commands[1].seconds == 0.15, "press defaults to 0.15 s");
    Check(ok.commands[2].name == "START" && ok.commands[2].seconds == 0.3, "press names are case insensitive");
    Check(ok.commands[6].a == 0 && ok.commands[6].b == 1 && ok.commands[6].seconds == 2, "stick");
    Check(ok.commands[8].name == "W" && ok.commands[8].seconds == 1.5, "key with hold");
    Check(ok.commands[12].name == "reached the menu", "marker keeps the text, trimmed");
    Check(ok.commands[13].name == "eatlead_glyphs: button sheet at [0-9A-F]+" &&
              ok.commands[13].seconds == 30,
          "wait_for: regex is everything before the timeout");
    Check(ok.commands[14].op == Command::Op::kQuit && ok.commands[14].line == 17, "line numbers");
  }
  const ParseResult bad = Parse(
      "wait\n"
      "press Z\n"
      "stick Q 0 0 1\n"
      "stick L 2 0 1\n"
      "click LeftButton\n"
      "screenshot bad/name\n"
      "wait_for no-timeout\n"
      "jump\n"
      "quit now\n"
      "hold A 2\n"
      "wait -1");
  Check(bad.commands.empty(), "nothing in a bad script parses");
  Check(bad.errors.size() == 11, Text("an error per bad line, got %zu", bad.errors.size()));
  Check(!bad.errors.empty() && bad.errors[0].starts_with("line 1:"), "errors name the line");
}

// notes/review-autoplay.md A2: a huge duration overflowed to no wait at all, or to one that never ends.
void TestDurationCap() {
  const ParseResult at_cap = Parse(
      "wait 3600\n"
      "press A 3600\n"
      "stick L 0 0 3600\n"
      "key W 3600\n"
      "mousemove 1 1 3600\n"
      "click LMB 3600\n"
      "wait_for x 3600");
  Check(at_cap.errors.empty() && at_cap.commands.size() == 7,
        Text("3600 s is allowed everywhere, got %zu errors", at_cap.errors.size()));
  const ParseResult over = Parse(
      "wait 3600.5\n"
      "wait 1e300\n"
      "press A 1e9\n"
      "stick L 1 1 1e300\n"
      "key W 4000\n"
      "mousemove 1 1 1e12\n"
      "click LMB 1e5\n"
      "wait_for x 1e9\n"
      "wait_for x 1e300");
  Check(over.commands.empty(), Text("no over-long duration parses, got %zu", over.commands.size()));
  Check(over.errors.size() == 9, Text("an error per over-long line, got %zu", over.errors.size()));
  Check(!over.errors.empty() && over.errors[0].find("limited to 3600 s") != std::string::npos,
        "the error says why");
}

// A slow game (a pad read every 400 ms) still sees every press and every release: each lasts two
// reads, not just its seconds (notes/bugs.md "Flaky under load").
void TestSlowPadReads() {
  FakeBackend b;
  auto Seen = [&b](const std::string& prefix) {
    for (const std::string& e : b.events) {
      if (e.starts_with(prefix)) return true;
    }
    return false;
  };
  b.poll_ms = 400;
  Run(Parse("press START\npress A\nstick L 0 1 0.1\nquit").commands, b);
  // START down at 0, held to the second read after it (800), released, up for two reads (1600).
  Check(Seen("0 pad 0010"), "slow reads: START goes down at once");
  Check(Seen("800 pad 0000"), "slow reads: START is held for two reads, not 0.15 s");
  Check(Seen("1600 pad 1000"), "slow reads: the release lasts two reads before A");
  Check(Seen("2400 pad 0000"), "slow reads: A is held for two reads");
  Check(Seen("4000 quit"), "slow reads: the stick is held for two reads too");
}

// press_until: presses until the line comes (a menu that is not ready yet swallows the first ones).
void TestPressUntil() {
  const ParseResult p = Parse(
      "press_until A 4 eatlead: loading maps.3e7adf58b645e78e\\.map 120\n"
      "press_until L3 3 x 3 9\n"
      "press_until Q 4 x 10\n"
      "press_until A 0 x 10\n"
      "press_until A 4 10\n");
  Check(p.commands.size() == 2 && p.errors.size() == 3,
        Text("press_until: two good lines, three errors, got %zu and %zu", p.commands.size(),
             p.errors.size()));
  Check(p.commands.size() == 2 && p.commands[0].value == "A" && p.commands[0].a == 4 &&
            p.commands[0].seconds == 120 &&
            p.commands[0].name == "eatlead: loading maps.3e7adf58b645e78e\\.map",
        "press_until: button, interval, regex, timeout");
  Check(p.commands.size() == 2 && p.commands[1].value == "L3" && p.commands[1].a == 3 &&
            p.commands[1].name == "x 3" && p.commands[1].seconds == 9,
        "press_until: a button name holding the interval's digit");

  FakeBackend never;
  never.log_matches = false;
  const RunResult r = Run(Parse("press_until A 4 x 10\nmarker after").commands, never);
  int presses = 0;
  for (const std::string& e : never.events) {
    presses += e.find("pad 1000") != std::string::npos;
  }
  Check(presses == 3 && r.failures == 1, Text("press_until: 3 presses in 10 s every 4, then a failure, got %d", presses));
  FakeBackend at_once;
  const RunResult r2 = Run(Parse("press_until A 4 x 10").commands, at_once);
  int once = 0;
  for (const std::string& e : at_once.events) {
    once += e.find("pad 1000") != std::string::npos;
  }
  Check(once == 1 && r2.failures == 0, "press_until: one press when the line comes at once");
}

// set: a runtime setting at a scripted moment (the flow suite fakes a focus loss with it).
void TestSet() {
  const ParseResult p = Parse(
      "set eatlead_focus.debug_fake_focus_loss_s 1\n"
      "set eatlead_kbm.prompt_font  C:/Fonts/a b.ttf \n"
      "set only_a_name\n"
      "set\n");
  Check(p.commands.size() == 2 && p.errors.size() == 2,
        Text("set: two good lines, two errors, got %zu and %zu", p.commands.size(), p.errors.size()));
  Check(p.commands.size() == 2 && p.commands[0].op == Command::Op::kSet &&
            p.commands[0].name == "eatlead_focus.debug_fake_focus_loss_s" &&
            p.commands[0].value == "1",
        "set: name and value");
  Check(p.commands.size() == 2 && p.commands[1].value == "C:/Fonts/a b.ttf",
        "set: the value is the rest of the line, trimmed");
  FakeBackend b;
  const RunResult r = Run(Parse("wait 1\nset a.b 2\nset no_such_setting 3\nmarker after").commands, b);
  Check(Has(b, "1000 set a.b=2"), "set runs at its point in the script");
  Check(r.failures == 1 && Has(b, "1000 marker after"), "a failed set counts and the run goes on");
}

void TestRun() {
  FakeBackend b;
  const ParseResult p = Parse(
      "press A\n"
      "hold RT\n"
      "stick L 0 1 1\n"
      "release RT\n"
      "key Space\n"
      "mousemove 101 -7 0.1\n"
      "click RMB\n"
      "screenshot shot\n"
      "marker hello\n"
      "wait_for foo 2\n"
      "quit\n"
      "press B\n");
  const RunResult r = Run(p.commands, b);
  Check(r.quit && r.failures == 0, "runs to quit");
  Check(Has(b, "0 pad 1000 lt0 rt0 l(0,0) r(0,0)"), "A goes down at once");
  Check(Has(b, "150 pad 0000 lt0 rt0 l(0,0) r(0,0)"), "and up after 0.15 s");
  Check(Has(b, "210 pad 0000 lt0 rt255 l(0,0) r(0,0)"), "hold RT after the release gap");
  Check(Has(b, "210 pad 0000 lt0 rt255 l(0,32767) r(0,0)"), "stick up with RT still held");
  Check(Has(b, "1210 pad 0000 lt0 rt255 l(0,0) r(0,0)"), "stick back to centre after 1 s");
  Check(Has(b, "1210 pad 0000 lt0 rt0 l(0,0) r(0,0)"), "RT released");
  Check(Has(b, "1210 key Space down") && Has(b, "1310 key Space up"), "key tap 0.1 s");
  Check(b.mouse_x == 101 && b.mouse_y == -7, "mouse move total is exact");
  Check(b.mouse_events == 10, "spread over 10 ms steps");
  Check(Has(b, "1470 mouse RMB down") && Has(b, "1570 mouse RMB up"), "click");
  Check(Has(b, "1630 screenshot shot") && Has(b, "1630 marker hello"), "screenshot and marker");
  Check(Has(b, "1630 quit"), "quit");
  bool b_pressed = false;
  for (const std::string& e : b.events) {
    b_pressed = b_pressed || e.find("pad 2000") != std::string::npos;
  }
  Check(!b_pressed, "nothing runs after quit");
  Check(b.pad_ == PadState{}, "quit leaves the pad neutral");

  FakeBackend fail;
  fail.log_matches = false;
  fail.screenshot_ok = false;
  const RunResult rf = Run(Parse("wait_for never 3\nscreenshot s\nmarker after").commands, fail);
  Check(rf.failures == 2 && !rf.quit, "timeouts and failed screenshots count, the run goes on");
  Check(Has(fail, "3000 marker after"), "wait_for timeout waited its full time");

  FakeBackend stop;
  stop.stop_at = std::chrono::milliseconds(500);
  const RunResult rs = Run(Parse("hold A\nwait 10\npress B").commands, stop);
  Check(rs.stopped, "a stop during a wait ends the run");
  bool any_b = false;
  for (const std::string& e : stop.events) {
    any_b = any_b || e.find("pad 3000") != std::string::npos;
  }
  Check(!any_b, "nothing after the stop");

  // A stop during a wait_for (the app closing) is not a timeout, and ends the run.
  FakeBackend stop_wait;
  stop_wait.log_matches = false;
  stop_wait.stop_at = std::chrono::milliseconds(500);
  const RunResult rw = Run(Parse("wait_for never 3\nmarker after").commands, stop_wait);
  Check(rw.stopped && rw.failures == 0, "a stop during wait_for ends the run without a failure");
  Check(!Has(stop_wait, "3000 marker after"), "nothing after a stopped wait_for");

  FakeBackend end;
  Run(Parse("hold A\nhold LT").commands, end);
  Check(end.pad_ == PadState{}, "the end of a script releases everything");
}

}  // namespace

int main() {
  TestParse();
  TestDurationCap();
  TestSet();
  TestSlowPadReads();
  TestPressUntil();
  TestRun();
  if (g_failures == 0) {
    std::printf("autoplay_script_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
