// eatlead - autoplay test harness: parser and runner. See eatlead_autoplay_script.h.

#include "eatlead_autoplay_script.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

namespace eatlead::autoplay {

namespace {

// printf-style text, so this file builds with any C++20 library (the tests run on old GCCs too).
template <typename... Args>
std::string Text(const char* format, Args... args) {
  char buffer[512];
  std::snprintf(buffer, sizeof(buffer), format, args...);
  return buffer;
}

constexpr double kDefaultPressSeconds = 0.15;
constexpr double kDefaultKeySeconds = 0.1;
// Longer durations are refused: past it a wait is a typo, and near the top of the double range the
// millisecond conversion overflows and the wait ends at once.
constexpr double kMaxSeconds = 3600.0;
// After a release, so the game polls the pad (or keys) up before a following press.
constexpr std::chrono::milliseconds kReleaseGap{60};
constexpr uint64_t kPadPollsPerChange = 2;
constexpr std::chrono::milliseconds kMouseStep{10};

std::string Lower(std::string_view s) {
  std::string out(s);
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return out;
}

std::string Upper(std::string_view s) {
  std::string out(s);
  for (char& c : out) {
    if (c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - 'a' + 'A');
    }
  }
  return out;
}

std::string_view Trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) {
    s.remove_prefix(1);
  }
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
    s.remove_suffix(1);
  }
  return s;
}

std::vector<std::string_view> Split(std::string_view s) {
  std::vector<std::string_view> out;
  size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) {
      ++i;
    }
    const size_t start = i;
    while (i < s.size() && s[i] != ' ' && s[i] != '\t') {
      ++i;
    }
    if (i > start) {
      out.push_back(s.substr(start, i - start));
    }
  }
  return out;
}

bool Number(std::string_view text, double& out) {
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
  return ec == std::errc() && ptr == text.data() + text.size() && std::isfinite(out);
}

struct PadInput {
  std::string_view name;
  uint16_t button;  // 0 for a trigger
  int trigger;      // 0 none, 1 left, 2 right
};
constexpr PadInput kPadInputs[] = {
    {"A", kPadA, 0},       {"B", kPadB, 0},         {"X", kPadX, 0},
    {"Y", kPadY, 0},       {"LB", kPadLB, 0},       {"RB", kPadRB, 0},
    {"LT", 0, 1},          {"RT", 0, 2},            {"L3", kPadL3, 0},
    {"R3", kPadR3, 0},     {"START", kPadStart, 0}, {"BACK", kPadBack, 0},
    {"UP", kPadUp, 0},     {"DOWN", kPadDown, 0},   {"LEFT", kPadLeft, 0},
    {"RIGHT", kPadRight, 0},
};

const PadInput* FindPadInput(std::string_view name) {
  const std::string upper = Upper(name);
  for (const PadInput& input : kPadInputs) {
    if (input.name == upper) {
      return &input;
    }
  }
  return nullptr;
}

bool IsMouseButton(std::string_view name) {
  for (std::string_view b : {"LMB", "RMB", "MMB", "Mouse4", "Mouse5"}) {
    if (name == b) {
      return true;
    }
  }
  return false;
}

std::chrono::milliseconds Ms(double seconds) {
  return std::chrono::milliseconds(static_cast<int64_t>(std::llround(std::max(0.0, seconds) * 1000.0)));
}

}  // namespace

bool IsPadInput(std::string_view name) {
  return FindPadInput(name) != nullptr;
}

ParseResult Parse(std::string_view text) {
  ParseResult result;
  int line_number = 0;
  size_t pos = 0;
  while (pos <= text.size()) {
    const size_t end = std::min(text.find('\n', pos), text.size());
    const std::string_view line = Trim(text.substr(pos, end - pos));
    pos = end + 1;
    ++line_number;
    if (line.empty() || line.front() == '#') {
      if (end == text.size()) break;
      continue;
    }
    const std::vector<std::string_view> t = Split(line);
    const std::string op = Lower(t[0]);
    Command c;
    c.line = line_number;
    auto error = [&](std::string message) {
      result.errors.push_back(Text("line %d: %s: %.*s", line_number, message.c_str(),
                                   static_cast<int>(line.size()), line.data()));
    };
    auto optional_seconds = [&](size_t index, double fallback, double& out) {
      if (t.size() <= index) {
        out = fallback;
        return true;
      }
      return Number(t[index], out) && out >= 0.0;
    };
    bool ok = true;
    if (op == "wait") {
      c.op = Command::Op::kWait;
      ok = t.size() == 2 && Number(t[1], c.seconds) && c.seconds >= 0.0;
      if (!ok) error("expected: wait <seconds>");
    } else if (op == "press" || op == "hold" || op == "release") {
      c.op = op == "press" ? Command::Op::kPress
             : op == "hold" ? Command::Op::kHold
                            : Command::Op::kRelease;
      ok = t.size() >= 2 && (FindPadInput(t[1]) || (op == "release" && Lower(t[1]) == "all"));
      if (ok) {
        c.name = Upper(t[1]);
        ok = op == "press" ? t.size() <= 3 && optional_seconds(2, kDefaultPressSeconds, c.seconds)
                           : t.size() == 2;
      }
      if (!ok) error(Text("expected: %s <pad button>%s", op.c_str(), op == "press" ? " [seconds]" : ""));
    } else if (op == "stick") {
      c.op = Command::Op::kStick;
      ok = t.size() == 5 && (Upper(t[1]) == "L" || Upper(t[1]) == "R") && Number(t[2], c.a) &&
           Number(t[3], c.b) && Number(t[4], c.seconds) && std::fabs(c.a) <= 1.0 &&
           std::fabs(c.b) <= 1.0 && c.seconds >= 0.0;
      if (ok) c.name = Upper(t[1]);
      if (!ok) error("expected: stick <L|R> <x -1..1> <y -1..1> <seconds>");
    } else if (op == "key") {
      c.op = Command::Op::kKey;
      ok = t.size() >= 2 && t.size() <= 3 && optional_seconds(2, kDefaultKeySeconds, c.seconds);
      if (ok) c.name = std::string(t[1]);
      if (!ok) error("expected: key <key name> [seconds]");
    } else if (op == "mousemove") {
      c.op = Command::Op::kMouseMove;
      ok = t.size() >= 3 && t.size() <= 4 && Number(t[1], c.a) && Number(t[2], c.b) &&
           optional_seconds(3, 0.0, c.seconds);
      if (!ok) error("expected: mousemove <dx> <dy> [seconds]");
    } else if (op == "click") {
      c.op = Command::Op::kClick;
      ok = t.size() >= 2 && t.size() <= 3 && IsMouseButton(t[1]) &&
           optional_seconds(2, kDefaultKeySeconds, c.seconds);
      if (ok) c.name = std::string(t[1]);
      if (!ok) error("expected: click <LMB|RMB|MMB|Mouse4|Mouse5> [seconds]");
    } else if (op == "screenshot") {
      c.op = Command::Op::kScreenshot;
      ok = t.size() == 2 && std::ranges::all_of(t[1], [](char ch) {
             return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                    ch == '_' || ch == '-';
           });
      if (ok) c.name = std::string(t[1]);
      if (!ok) error("expected: screenshot <name of letters, digits, - and _>");
    } else if (op == "marker") {
      c.op = Command::Op::kMarker;
      c.name = std::string(Trim(line.substr(t[0].size())));
    } else if (op == "wait_for") {
      c.op = Command::Op::kWaitFor;
      ok = t.size() >= 3 && Number(t.back(), c.seconds) && c.seconds > 0.0;
      if (ok) {
        const std::string_view rest = line.substr(t[0].size());
        c.name = std::string(Trim(rest.substr(0, rest.rfind(t.back()))));
      }
      if (!ok) error("expected: wait_for <log regex> <timeout seconds>");
    } else if (op == "press_until") {
      // press_until <button> <every s> <regex> <timeout s>
      c.op = Command::Op::kPressUntil;
      ok = t.size() >= 5 && FindPadInput(t[1]) && Number(t[2], c.a) && c.a > 0.0 &&
           Number(t.back(), c.seconds) && c.seconds > 0.0 && c.a <= kMaxSeconds;
      if (ok) {
        c.value = Upper(t[1]);
        const std::string_view rest = line.substr(t[0].size());
        const size_t after_button = rest.find(t[1]) + t[1].size();
        const size_t from = rest.find(t[2], after_button) + t[2].size();
        c.name = std::string(Trim(rest.substr(from, rest.rfind(t.back()) - from)));
      }
      if (!ok) error("expected: press_until <pad button> <every seconds> <log regex> <timeout seconds>");
    } else if (op == "set") {
      c.op = Command::Op::kSet;
      ok = t.size() >= 3;
      if (ok) {
        c.name = std::string(t[1]);
        const std::string_view rest = Trim(line.substr(t[0].size()));
        c.value = std::string(Trim(rest.substr(t[1].size())));
      }
      if (!ok) error("expected: set <setting> <value>");
    } else if (op == "quit") {
      c.op = Command::Op::kQuit;
      ok = t.size() == 1;
      if (!ok) error("expected: quit");
    } else {
      ok = false;
      error("unknown command");
    }
    if (ok && c.seconds > kMaxSeconds) {
      ok = false;
      error(Text("durations are limited to %.0f s", kMaxSeconds));
    }
    if (ok) {
      result.commands.push_back(std::move(c));
    }
    if (end == text.size()) break;
  }
  return result;
}

namespace {

void SetInput(PadState& pad, const std::string& name, bool down) {
  const PadInput* input = FindPadInput(name);
  if (!input) {
    return;
  }
  if (input->trigger == 1) {
    pad.left_trigger = down ? 255 : 0;
  } else if (input->trigger == 2) {
    pad.right_trigger = down ? 255 : 0;
  } else if (down) {
    pad.buttons = static_cast<uint16_t>(pad.buttons | input->button);
  } else {
    pad.buttons = static_cast<uint16_t>(pad.buttons & ~input->button);
  }
}

int16_t Axis(double v) {
  return static_cast<int16_t>(std::lround(std::clamp(v, -1.0, 1.0) * 32767.0));
}

}  // namespace

RunResult Run(const std::vector<Command>& commands, Backend& backend) {
  RunResult result;
  PadState pad;
  auto sleep = [&](std::chrono::milliseconds d) {
    if (!backend.Sleep(d)) {
      result.stopped = true;
      return false;
    }
    return true;
  };
  // SetPad, then at least `d` and at least kPadPollsPerChange reads of the pad.
  auto set_pad_for = [&](std::chrono::milliseconds d) {
    backend.SetPad(pad);
    const uint64_t mark = backend.PadPolls();
    if (!sleep(d) || !backend.WaitPadPolls(mark + kPadPollsPerChange)) {
      result.stopped = true;
      return false;
    }
    return true;
  };
  for (const Command& c : commands) {
    switch (c.op) {
      case Command::Op::kWait:
        if (!sleep(Ms(c.seconds))) return result;
        break;
      case Command::Op::kPress:
        SetInput(pad, c.name, true);
        if (!set_pad_for(Ms(c.seconds))) return result;
        SetInput(pad, c.name, false);
        if (!set_pad_for(kReleaseGap)) return result;
        break;
      case Command::Op::kHold:
        SetInput(pad, c.name, true);
        backend.SetPad(pad);
        break;
      case Command::Op::kRelease:
        if (c.name == "ALL") {
          pad = {};
        } else {
          SetInput(pad, c.name, false);
        }
        backend.SetPad(pad);
        break;
      case Command::Op::kStick: {
        int16_t& x = c.name == "L" ? pad.lx : pad.rx;
        int16_t& y = c.name == "L" ? pad.ly : pad.ry;
        x = Axis(c.a);
        y = Axis(c.b);
        if (!set_pad_for(Ms(c.seconds))) return result;
        x = 0;
        y = 0;
        backend.SetPad(pad);
        break;
      }
      case Command::Op::kKey:
        backend.Key(c.name, true);
        if (!sleep(Ms(c.seconds))) return result;
        backend.Key(c.name, false);
        if (!sleep(kReleaseGap)) return result;
        break;
      case Command::Op::kMouseMove: {
        const auto total = Ms(c.seconds);
        const int64_t steps = std::max<int64_t>(1, total / kMouseStep);
        double sent_x = 0.0, sent_y = 0.0;
        for (int64_t i = 1; i <= steps; ++i) {
          // Whole counts, with the remainder carried, so the total is exact.
          const double want_x = std::round(c.a * i / steps);
          const double want_y = std::round(c.b * i / steps);
          backend.MouseMove(want_x - sent_x, want_y - sent_y);
          sent_x = want_x;
          sent_y = want_y;
          if (steps > 1 && !sleep(kMouseStep)) return result;
        }
        break;
      }
      case Command::Op::kClick:
        backend.MouseButton(c.name, true);
        if (!sleep(Ms(c.seconds))) return result;
        backend.MouseButton(c.name, false);
        if (!sleep(kReleaseGap)) return result;
        break;
      case Command::Op::kScreenshot:
        if (!backend.Screenshot(c.name)) {
          ++result.failures;
          backend.Log(Text("line %d: screenshot %s failed", c.line, c.name.c_str()));
        }
        break;
      case Command::Op::kMarker:
        backend.Marker(c.name);
        break;
      case Command::Op::kPressUntil: {
        // Press, then wait up to `every` for the line; again until it comes or the time runs out.
        bool matched = false;
        for (double spent = 0.0; spent < c.seconds && !matched; spent += c.a) {
          SetInput(pad, c.value, true);
          if (!set_pad_for(Ms(kDefaultPressSeconds))) return result;
          SetInput(pad, c.value, false);
          if (!set_pad_for(kReleaseGap)) return result;
          matched = backend.WaitForLog(c.name, Ms(std::min(c.a, c.seconds - spent)));
          if (!matched && backend.Stopping()) {
            result.stopped = true;
            return result;
          }
        }
        if (!matched) {
          ++result.failures;
          backend.Log(Text("line %d: press_until %s '%s' timed out after %g s", c.line,
                           c.value.c_str(), c.name.c_str(), c.seconds));
        }
        break;
      }
      case Command::Op::kSet:
        if (!backend.SetSetting(c.name, c.value)) {
          ++result.failures;
          backend.Log(Text("line %d: set %s %s failed", c.line, c.name.c_str(), c.value.c_str()));
        }
        break;
      case Command::Op::kWaitFor:
        if (!backend.WaitForLog(c.name, Ms(c.seconds))) {
          if (backend.Stopping()) {
            result.stopped = true;
            return result;
          }
          ++result.failures;
          backend.Log(Text("line %d: wait_for '%s' timed out after %g s", c.line, c.name.c_str(),
                           c.seconds));
        }
        break;
      case Command::Op::kQuit:
        backend.SetPad({});
        backend.Quit();
        result.quit = true;
        return result;
    }
  }
  backend.SetPad({});
  return result;
}

}  // namespace eatlead::autoplay
