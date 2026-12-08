// eatlead - autoplay test harness: the script language and its runner, with no SDK or guest
// dependency (port/tests/autoplay_script_test.cpp drives it with a fake backend).
// See notes/autoplay.md for the language.

#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace eatlead::autoplay {

// XInput button bits.
enum PadButton : uint16_t {
  kPadUp = 0x0001,
  kPadDown = 0x0002,
  kPadLeft = 0x0004,
  kPadRight = 0x0008,
  kPadStart = 0x0010,
  kPadBack = 0x0020,
  kPadL3 = 0x0040,
  kPadR3 = 0x0080,
  kPadLB = 0x0100,
  kPadRB = 0x0200,
  kPadA = 0x1000,
  kPadB = 0x2000,
  kPadX = 0x4000,
  kPadY = 0x8000,
};

// The pad the script holds, in XInput terms. Triggers are their own fields, not buttons.
struct PadState {
  uint16_t buttons = 0;
  uint8_t left_trigger = 0;
  uint8_t right_trigger = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;

  bool operator==(const PadState&) const = default;
};

struct Command {
  enum class Op : uint8_t {
    kWait,        // seconds
    kPress,       // pad input, seconds held
    kHold,        // pad input
    kRelease,     // pad input, or all when name == "all"
    kStick,       // stick (L/R), x, y, seconds
    kKey,         // key name, seconds held
    kMouseMove,   // dx, dy counts, seconds to spread them over
    kClick,       // mouse button name, seconds held
    kScreenshot,  // name
    kMarker,      // text
    kWaitFor,     // regex, timeout seconds
    kSet,         // setting name, value
    kPressUntil,  // pad input (value), regex (name), every a seconds, timeout seconds
    kQuit,
  };
  Op op = Op::kWait;
  int line = 0;
  std::string name;  // button, key, stick, mouse button, screenshot name, marker text, regex,
                     // setting
  std::string value;  // set: the value, as the setting's text
  double a = 0.0;    // seconds, x, dx, timeout
  double b = 0.0;    // y, dy
  double seconds = 0.0;
};

struct ParseResult {
  std::vector<Command> commands;
  std::vector<std::string> errors;  // "line N: ..."
};

ParseResult Parse(std::string_view text);

// Pad input names: A B X Y LB RB LT RT L3 R3 START BACK UP DOWN LEFT RIGHT (case insensitive).
bool IsPadInput(std::string_view name);

// What the runner drives. The engine side implements it; the test fakes it.
class Backend {
 public:
  virtual ~Backend() = default;
  virtual void SetPad(const PadState& pad) = 0;
  // How many times the game has read the pad so far, and a wait until it has read it `count` times
  // (false when the run is being stopped). A press stays down, and a release up, for at least two
  // reads, so a slow frame cannot swallow it.
  virtual uint64_t PadPolls() = 0;
  virtual bool WaitPadPolls(uint64_t count) = 0;
  virtual void Key(const std::string& key, bool down) = 0;
  virtual void MouseMove(double dx, double dy) = 0;
  virtual void MouseButton(const std::string& button, bool down) = 0;
  // Returns once the screenshot is written (or failed, false).
  virtual bool Screenshot(const std::string& name) = 0;
  virtual void Marker(const std::string& text) = 0;
  // Waits for a log line matching `regex` that is written after the call starts. False on timeout.
  virtual bool WaitForLog(const std::string& regex, std::chrono::milliseconds timeout) = 0;
  // Sleeps; false when the run is being stopped.
  virtual bool Sleep(std::chrono::milliseconds duration) = 0;
  // True once the run is being stopped (the app is shutting down).
  virtual bool Stopping() = 0;
  // Sets a registered setting from its text, at the runtime layer. False when it is unknown or the
  // text does not fit it.
  virtual bool SetSetting(const std::string& name, const std::string& value) = 0;
  virtual void Quit() = 0;
  virtual void Log(const std::string& text) = 0;
};

struct RunResult {
  int failures = 0;  // wait_for timeouts, failed screenshots and failed sets
  bool stopped = false;
  bool quit = false;
};

// Runs the commands in order. Mouse moves over time are sent in 10 ms steps.
RunResult Run(const std::vector<Command>& commands, Backend& backend);

}  // namespace eatlead::autoplay
