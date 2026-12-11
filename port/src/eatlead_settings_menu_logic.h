// eatlead - the PC Settings menu's model: its rows, the menu state machine and pad navigation.
// No SDK: the settings are reached through a Backend, so tests run it against a fake one. The SDK
// side (registry, input, drawing, restart) is eatlead_settings_menu.cpp. See notes/settings-menu.md.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "eatlead_strings.h"

namespace eatlead::settings_menu {

enum class Page : uint8_t { kDisplay, kGraphics, kAudio, kControls, kKeys, kGameplay, kUpdates, kCount };

enum class Control : uint8_t {
  kToggle,    // a bool setting
  kChoice,    // one of `choices`, each of which may set several settings
  kSlider,    // a number between min and max
  kBinding,   // an eatlead_keys binding: keys captured from the keyboard and mouse
  kAction,    // a button: `action`
  kAdvanced,  // shows or hides the page's advanced rows
};

// When a change takes effect, as the row's tag shows it.
enum class Applies : uint8_t {
  kFromMode,   // from the setting's mode: restart for kRequiresRestart and frozen settings
  kNow,
  kRestart,    // counted in the restart banner
  kNextStart,  // read at the next start (the updater), not counted in the banner
};

enum class Action : uint8_t {
  kNone, kResetPage, kResetAll, kRollback, kVerify, kWizard, kChooseSave,
  kControllerLayout,  // close the panel and walk to the game's Controller Layout screen
};

// How a slider's value is shown.
enum class Number : uint8_t { kInt, kPercent, kDegrees, kTimes, kSensitivity };

struct Assign {
  std::string setting;
  std::string value;
};

struct Choice {
  std::string label;  // a string key, or "=" followed by the text to show as is
  std::vector<Assign> assigns;
};

struct Row {
  Page page = Page::kDisplay;
  std::string label;  // string keys
  std::string help;
  Control control = Control::kToggle;
  std::string setting;  // the setting of a toggle, slider, binding or action
  std::vector<Choice> choices;
  double min = 0.0, max = 1.0, step = 0.1;
  bool log_scale = false;  // step multiplies instead of adds
  bool invert = false;     // the slider shows max at the left (a "reduction" setting)
  Number number = Number::kInt;
  Applies applies = Applies::kFromMode;
  bool advanced = false;
  // Shown only when this setting's value is one of these (and the setting exists).
  std::string visible_setting;
  std::vector<std::string> visible_values;
  Action action = Action::kNone;

  // Every setting the row reads or writes.
  std::vector<std::string> Settings() const;
};

// The menu's rows, in page order. eatlead_settings_menu_rows.cpp.
const std::vector<Row>& Rows();

enum class Mode : uint8_t {
  kNormal,
  kRestart,  // kRequiresRestart: changes now, applies at the next start
  kFrozen,   // cannot change while the game runs (kInitOnly, kLockedInGame): the backend keeps
             // the change for the next start
};

class Backend {
 public:
  virtual ~Backend() = default;
  // Whether the setting is registered (a driver that is not loaded has none).
  virtual bool Has(std::string_view name) const = 0;
  // The value that applies, or will apply at the next start.
  virtual std::string Get(std::string_view name) const = 0;
  virtual bool Set(std::string_view name, std::string_view text) = 0;
  // Our shipping default (the title layer's, else the registered one).
  virtual std::string Default(std::string_view name) const = 0;
  // Back to our default. False when the setting refused.
  virtual bool Reset(std::string_view name) = 0;
  virtual Mode GetMode(std::string_view name) const = 0;
  // Whether a change of this setting waits for the next start.
  virtual bool Pending(std::string_view name) const = 0;
  // A higher layer (command line, lock) holds the value, so the menu cannot change it.
  virtual bool Locked(std::string_view name) const = 0;
};

// Equal as numbers when both parse as numbers ("0" and "0.0"), as bools when both are bools, as
// text otherwise.
bool SameValue(std::string_view a, std::string_view b);

// Splits binding text ("Space,Return") into keys, trimmed.
std::vector<std::string> SplitKeys(std::string_view text);
std::string JoinKeys(const std::vector<std::string>& keys);

enum class Command : uint8_t {
  kUp, kDown, kLeft, kRight,
  kAccept,    // A
  kBack,      // B, START, BACK
  kDefault,   // Y
  kAlt,       // X: remove the last key on a binding, else restart now
  kPrevPage,  // LB
  kNextPage,  // RB
};
const char* CommandName(Command command);

enum class State : uint8_t {
  kClosed,
  kBrowse,
  kCapture,         // waiting for a key for the current binding
  kConfirmRestart,  // in a level: "progress since the last checkpoint is lost"
  kConfirmResetPage,
  kConfirmResetAll,
  kConfirmRollback,
};

struct Effect {
  enum Kind : uint8_t {
    kNone,
    kChanged,       // settings changed: save the config
    kStartCapture,  // begin a key capture for the current row
    kRestart,       // restart the app now
    kClosed,
    kControllerLayout,  // closed, to walk to the game's Controller Layout screen
  } kind = kNone;
  std::string what;  // for the log: the setting and its new value, or the action
};

class Menu {
 public:
  Menu(Backend& backend, const std::vector<Row>& rows) : backend_(backend), rows_(rows) {}

  void Open();
  void Close();
  bool IsOpen() const { return state_ != State::kClosed; }
  State GetState() const { return state_; }
  Page GetPage() const { return page_; }
  size_t GetCursor() const { return cursor_; }
  void SetInLevel(bool in_level) { in_level_ = in_level; }
  // False when the launcher knows no previous version is kept: the Rollback row is hidden (unless a
  // rollback is already scheduled, so it can still be taken back). Unknown stays true.
  void SetRollbackAvailable(bool available) { rollback_available_ = available; }
  // Whether the panel replaced the game's Options dialog, so the menu behind it has its Options row
  // focused: only then can the Controller layout row walk there. Hidden otherwise.
  void SetLayoutAvailable(bool available) { layout_available_ = available; }

  Effect Handle(Command command);
  // The end of a key capture: the key's binding text, or empty when it was canceled.
  Effect OnCaptured(std::optional<std::string> key);
  // Mouse: point the cursor at a visible row.
  void SetCursor(size_t index);
  void SetPage(Page page);

  // The rows of the current page that are shown, in order.
  std::vector<const Row*> Visible() const;
  bool IsShown(const Row& row) const;
  std::string ValueText(const Row& row, Lang lang) const;
  // The row's tag: empty for now, else "Restart" or "Next start" in the language.
  std::string AppliesText(const Row& row, Lang lang) const;
  Applies GetApplies(const Row& row) const;
  bool DiffersFromDefault(const Row& row) const;
  bool IsLocked(const Row& row) const;
  // Settings changed this session that wait for a restart.
  int PendingCount() const;
  const Row* Current() const;

 private:
  Effect Change(const Row& row, int direction);
  Effect ResetRow(const Row& row);
  Effect ResetRows(bool all_pages);
  Effect DoAction(const Row& row);
  Effect Set(std::string_view name, std::string_view value);
  std::optional<size_t> CurrentChoice(const Row& row) const;
  double SliderValue(const Row& row) const;

  Backend& backend_;
  const std::vector<Row>& rows_;
  State state_ = State::kClosed;
  Page page_ = Page::kDisplay;
  size_t cursor_ = 0;
  bool in_level_ = false;
  bool rollback_available_ = true;
  bool layout_available_ = false;
  bool show_advanced_[static_cast<size_t>(Page::kCount)] = {};
};

// Pad buttons (XINPUT_GAMEPAD bits) to menu commands: presses on their edge, directions (D-pad or
// left stick) repeating while held, like the game's own menus.
class PadNav {
 public:
  static constexpr double kRepeatDelay = 0.40;
  static constexpr double kRepeatInterval = 0.08;
  // A longer gap between polls is a stall (a load, a slow frame): only this much of it counts as
  // hold time, or a direction held across it would repeat (review SR3: a 1 s hitch stepped twice).
  // Below the repeat delay, so no single stall repeats; above a 4 fps frame, so the delay stays
  // 0.4 s down to 4 fps.
  static constexpr double kMaxPollGap = 0.25;

  std::vector<Command> Update(uint16_t buttons, int16_t lx, int16_t ly, double now_s);
  // Forget held buttons, so a button held while the menu opened does not count as a press.
  void Reset(uint16_t buttons_held);

 private:
  uint16_t previous_ = 0;
  int held_direction_ = -1;
  double next_repeat_ = 0.0;
  double last_update_ = -1.0;
};

}  // namespace eatlead::settings_menu
