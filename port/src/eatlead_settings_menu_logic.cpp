// eatlead - the PC Settings menu's model. See eatlead_settings_menu_logic.h.

#include "eatlead_settings_menu_logic.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>

namespace eatlead::settings_menu {

namespace {

std::string_view Trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
  return text;
}

std::optional<double> ParseNumber(std::string_view text) {
  text = Trim(text);
  if (text.empty()) {
    return std::nullopt;
  }
  double value = 0.0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc() || end != text.data() + text.size()) {
    return std::nullopt;
  }
  return value;
}

std::optional<bool> ParseBool(std::string_view text) {
  text = Trim(text);
  if (text == "true" || text == "1") return true;
  if (text == "false" || text == "0") return false;
  return std::nullopt;
}

// A number as setting text: an integer when it is one ("60", not "60.000000"), so integer settings
// take it too.
std::string NumberText(double value) {
  if (std::fabs(value - std::round(value)) < 1e-9 && std::fabs(value) < 1e15) {
    return std::to_string(static_cast<long long>(std::llround(value)));
  }
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%.6g", value);
  return buffer;
}

std::string ChoiceLabel(const Choice& choice, Lang lang) {
  if (!choice.label.empty() && choice.label[0] == '=') {
    return choice.label.substr(1);
  }
  return std::string(Tr(lang, choice.label));
}

constexpr uint16_t kDpadUp = 0x0001, kDpadDown = 0x0002, kDpadLeft = 0x0004, kDpadRight = 0x0008;
constexpr uint16_t kStart = 0x0010, kBackButton = 0x0020, kLb = 0x0100, kRb = 0x0200;
constexpr uint16_t kA = 0x1000, kB = 0x2000, kX = 0x4000, kY = 0x8000;
constexpr int16_t kStickThreshold = 16000;

// 0 up, 1 down, 2 left, 3 right, -1 none.
int Direction(uint16_t buttons, int16_t lx, int16_t ly) {
  if ((buttons & kDpadUp) || ly > kStickThreshold) return 0;
  if ((buttons & kDpadDown) || ly < -kStickThreshold) return 1;
  if ((buttons & kDpadLeft) || lx < -kStickThreshold) return 2;
  if ((buttons & kDpadRight) || lx > kStickThreshold) return 3;
  return -1;
}

}  // namespace

bool SameValue(std::string_view a, std::string_view b) {
  const auto na = ParseNumber(a);
  const auto nb = ParseNumber(b);
  if (na && nb) {
    return std::fabs(*na - *nb) <= 1e-9 * std::max(1.0, std::max(std::fabs(*na), std::fabs(*nb)));
  }
  const auto ba = ParseBool(a);
  const auto bb = ParseBool(b);
  if (ba && bb) {
    return *ba == *bb;
  }
  return Trim(a) == Trim(b);
}

std::vector<std::string> SplitKeys(std::string_view text) {
  std::vector<std::string> keys;
  while (!text.empty()) {
    const size_t comma = text.find(',');
    const std::string_view key = Trim(text.substr(0, comma));
    if (!key.empty()) {
      keys.emplace_back(key);
    }
    if (comma == std::string_view::npos) {
      break;
    }
    text.remove_prefix(comma + 1);
  }
  return keys;
}

std::string JoinKeys(const std::vector<std::string>& keys) {
  std::string text;
  for (const std::string& key : keys) {
    if (!text.empty()) text += ',';
    text += key;
  }
  return text;
}

const char* CommandName(Command command) {
  constexpr const char* kNames[] = {"up",     "down", "left",    "right", "accept",
                                    "back",   "default", "alt",  "prev_page", "next_page"};
  const size_t index = static_cast<size_t>(command);
  return index < std::size(kNames) ? kNames[index] : "?";
}

// --- Menu --------------------------------------------------------------------------------------

void Menu::Open() {
  if (state_ == State::kClosed) {
    state_ = State::kBrowse;
  }
  const auto visible = Visible();
  if (cursor_ >= visible.size()) {
    cursor_ = 0;
  }
}

void Menu::Close() {
  state_ = State::kClosed;
}

bool Menu::ForThisUpdater(const Row& row) const {
  switch (row.updater) {
    case Updater::kOurs:
      return !recomp_launcher_;
    case Updater::kRecompLauncher:
      return recomp_launcher_;
    case Updater::kAny:
      break;
  }
  return true;
}

bool Menu::IsShown(const Row& row) const {
  if (!ForThisUpdater(row)) {
    return false;
  }
  for (const std::string& name : row.Settings()) {
    if (!backend_.Has(name)) {
      return false;
    }
  }
  if (row.action == Action::kRollback && !rollback_available_ &&
      !ParseBool(backend_.Get(row.setting)).value_or(false)) {
    return false;
  }
  if (!row.visible_setting.empty()) {
    if (!backend_.Has(row.visible_setting)) {
      return false;
    }
    const std::string value = backend_.Get(row.visible_setting);
    if (std::none_of(row.visible_values.begin(), row.visible_values.end(),
                     [&value](const std::string& want) { return SameValue(value, want); })) {
      return false;
    }
  }
  if (row.control == Control::kAdvanced) {
    // Only when the page has an advanced row that would show.
    return std::any_of(rows_.begin(), rows_.end(), [this, &row](const Row& other) {
      if (other.page != row.page || !other.advanced) return false;
      for (const std::string& name : other.Settings()) {
        if (!backend_.Has(name)) return false;
      }
      return true;
    });
  }
  if (row.advanced && !show_advanced_[static_cast<size_t>(row.page)]) {
    return false;
  }
  return true;
}

std::vector<const Row*> Menu::Visible() const {
  std::vector<const Row*> visible;
  for (const Row& row : rows_) {
    if (row.page == page_ && IsShown(row)) {
      visible.push_back(&row);
    }
  }
  return visible;
}

const Row* Menu::Current() const {
  const auto visible = Visible();
  if (visible.empty()) {
    return nullptr;
  }
  return visible[std::min(cursor_, visible.size() - 1)];
}

void Menu::SetCursor(size_t index) {
  const size_t count = Visible().size();
  if (index < count) {
    cursor_ = index;
  }
}

void Menu::SetPage(Page page) {
  if (page != page_ && page < Page::kCount) {
    page_ = page;
    cursor_ = 0;
  }
}

std::optional<size_t> Menu::CurrentChoice(const Row& row) const {
  for (size_t i = 0; i < row.choices.size(); ++i) {
    const auto& assigns = row.choices[i].assigns;
    if (std::all_of(assigns.begin(), assigns.end(), [this](const Assign& assign) {
          return SameValue(backend_.Get(assign.setting), assign.value);
        })) {
      return i;
    }
  }
  return std::nullopt;
}

double Menu::SliderValue(const Row& row) const {
  return ParseNumber(backend_.Get(row.setting)).value_or(row.min);
}

Effect Menu::Set(std::string_view name, std::string_view value) {
  if (!backend_.Set(name, value)) {
    return {Effect::kNone, std::string(name) + " refused " + std::string(value)};
  }
  return {Effect::kChanged, std::string(name) + "=" + backend_.Get(name)};
}

Effect Menu::Change(const Row& row, int direction) {
  if (IsLocked(row)) {
    return {};
  }
  switch (row.control) {
    case Control::kToggle: {
      const bool on = ParseBool(backend_.Get(row.setting)).value_or(false);
      return Set(row.setting, on ? "false" : "true");
    }
    case Control::kChoice: {
      if (row.choices.empty()) return {};
      const size_t count = row.choices.size();
      const auto current = CurrentChoice(row);
      size_t next;
      if (!current) {
        next = direction > 0 ? 0 : count - 1;
      } else {
        next = (*current + count + (direction > 0 ? 1 : count - 1)) % count;
      }
      Effect effect;
      std::string what;
      for (const Assign& assign : row.choices[next].assigns) {
        effect = Set(assign.setting, assign.value);
        if (effect.kind != Effect::kChanged) {
          return effect;
        }
        what += (what.empty() ? "" : " ") + effect.what;
      }
      effect.what = what;
      return effect;
    }
    case Control::kSlider: {
      const int dir = row.invert ? -direction : direction;
      double value = SliderValue(row);
      if (row.log_scale) {
        value = dir > 0 ? value * row.step : value / row.step;
        // Keep 3 significant digits, so the steps stay readable.
        const double magnitude = std::pow(10.0, std::floor(std::log10(value)) - 2);
        value = std::round(value / magnitude) * magnitude;
      } else {
        value += row.step * dir;
        value = row.min + std::round((value - row.min) / row.step) * row.step;
      }
      value = std::clamp(value, row.min, row.max);
      return Set(row.setting, NumberText(value));
    }
    case Control::kAdvanced: {
      bool& shown = show_advanced_[static_cast<size_t>(row.page)];
      shown = !shown;
      return {Effect::kNone, shown ? "advanced shown" : "advanced hidden"};
    }
    case Control::kBinding:
    case Control::kAction:
      return {};
  }
  return {};
}

Effect Menu::ResetRow(const Row& row) {
  if (IsLocked(row) || row.control == Control::kAdvanced) {
    return {};
  }
  Effect effect{Effect::kChanged, "reset"};
  for (const std::string& name : row.Settings()) {
    if (backend_.Has(name)) {
      if (!backend_.Reset(name)) {
        effect.what += " " + name + "(refused)";
      } else {
        effect.what += " " + name + "=" + backend_.Get(name);
      }
    }
  }
  return effect;
}

Effect Menu::ResetRows(bool all_pages) {
  Effect effect{Effect::kChanged, all_pages ? "reset all" : "reset page"};
  int count = 0;
  for (const Row& row : rows_) {
    if ((!all_pages && row.page != page_) || IsLocked(row) || !ForThisUpdater(row)) {
      continue;
    }
    for (const std::string& name : row.Settings()) {
      if (backend_.Has(name) && !SameValue(backend_.Get(name), backend_.Default(name))) {
        if (backend_.Reset(name)) {
          ++count;
        }
      }
    }
  }
  effect.what += " (" + std::to_string(count) + " settings)";
  return effect;
}

Effect Menu::DoAction(const Row& row) {
  switch (row.action) {
    case Action::kResetPage:
      state_ = State::kConfirmResetPage;
      return {Effect::kNone, "confirm reset page"};
    case Action::kResetAll:
      state_ = State::kConfirmResetAll;
      return {Effect::kNone, "confirm reset all"};
    case Action::kRollback:
      if (ParseBool(backend_.Get(row.setting)).value_or(false)) {
        return Set(row.setting, "false");
      }
      state_ = State::kConfirmRollback;
      return {Effect::kNone, "confirm rollback"};
    case Action::kReport:
      state_ = State::kReport;
      report_phase_ = ReportPhase::kEdit;
      // The kind and the text stay from a dialog left without saving: typed text is never lost.
      report_item_ = ReportItem::kKind;
      return {Effect::kNone, "report dialog"};
    case Action::kVerify:
    case Action::kWizard:
    case Action::kChooseSave: {
      const bool on = ParseBool(backend_.Get(row.setting)).value_or(false);
      return Set(row.setting, on ? "false" : "true");
    }
    case Action::kNone:
      break;
  }
  return {};
}

Effect Menu::Handle(Command command) {
  switch (state_) {
    case State::kClosed:
      return {};
    case State::kCapture:
      if (command == Command::kBack) {
        state_ = State::kBrowse;
        return {Effect::kNone, "capture canceled"};
      }
      return {};
    case State::kConfirmRestart:
    case State::kConfirmResetPage:
    case State::kConfirmResetAll:
    case State::kConfirmRollback: {
      const State confirmed = state_;
      if (command == Command::kBack) {
        state_ = State::kBrowse;
        return {Effect::kNone, "confirm declined"};
      }
      if (command != Command::kAccept) {
        return {};
      }
      state_ = State::kBrowse;
      switch (confirmed) {
        case State::kConfirmRestart:
          return {Effect::kRestart, "restart (confirmed in a level)"};
        case State::kConfirmResetPage:
          return ResetRows(false);
        case State::kConfirmResetAll:
          return ResetRows(true);
        case State::kConfirmRollback: {
          const Row* row = Current();
          return row ? Set(row->setting, "true") : Effect{};
        }
        default:
          return {};
      }
    }
    case State::kReport:
      return HandleReport(command);
    case State::kBrowse:
      break;
  }

  const auto visible = Visible();
  if (!visible.empty() && cursor_ >= visible.size()) {
    cursor_ = visible.size() - 1;
  }
  const Row* row = visible.empty() ? nullptr : visible[cursor_];
  switch (command) {
    case Command::kUp:
      if (!visible.empty()) cursor_ = (cursor_ + visible.size() - 1) % visible.size();
      return {};
    case Command::kDown:
      if (!visible.empty()) cursor_ = (cursor_ + 1) % visible.size();
      return {};
    case Command::kPrevPage:
    case Command::kNextPage: {
      constexpr size_t kPages = static_cast<size_t>(Page::kCount);
      const size_t step = command == Command::kNextPage ? 1 : kPages - 1;
      page_ = static_cast<Page>((static_cast<size_t>(page_) + step) % kPages);
      cursor_ = 0;
      return {};
    }
    case Command::kLeft:
    case Command::kRight:
      return row ? Change(*row, command == Command::kRight ? 1 : -1) : Effect{};
    case Command::kAccept:
      if (!row) return {};
      switch (row->control) {
        case Control::kToggle:
        case Control::kChoice:
        case Control::kAdvanced:
          return Change(*row, 1);
        case Control::kBinding:
          if (IsLocked(*row)) return {};
          state_ = State::kCapture;
          return {Effect::kStartCapture, row->setting};
        case Control::kAction:
          return DoAction(*row);
        case Control::kSlider:
          return {};
      }
      return {};
    case Command::kDefault:
      return row ? ResetRow(*row) : Effect{};
    case Command::kAlt:
      if (row && row->control == Control::kBinding) {
        if (IsLocked(*row)) return {};
        auto keys = SplitKeys(backend_.Get(row->setting));
        if (keys.empty()) return {};
        keys.pop_back();
        return Set(row->setting, JoinKeys(keys));
      }
      if (PendingCount() == 0) {
        return {};
      }
      if (in_level_) {
        state_ = State::kConfirmRestart;
        return {Effect::kNone, "confirm restart"};
      }
      return {Effect::kRestart, "restart"};
    case Command::kBack:
      state_ = State::kClosed;
      return {Effect::kClosed, "closed"};
  }
  return {};
}

// --- Report a problem -------------------------------------------------------------------------

const std::vector<std::string>& ReportKinds() {
  static const std::vector<std::string> kinds = {"none",     "crash", "freeze", "graphics",
                                                 "sound",    "controls", "slow", "other"};
  return kinds;
}

std::string ReportDescription(size_t kind, std::string_view typed) {
  std::string text;
  if (kind > 0 && kind < ReportKinds().size()) {
    text = "Kind of problem: " + std::string(Tr(Lang::kEnglish, "report.kind." + ReportKinds()[kind])) + "\n";
    if (!typed.empty()) text += "\n";
  }
  text += typed;  // as typed: never trimmed, rewrapped or scrubbed
  return text;
}

std::string ReportResultText(const ReportOutcome& outcome, Lang lang) {
  if (outcome.saved) {
    std::string text = Fill(Fill(Tr(lang, "report.saved"), "file", outcome.file), "folder", outcome.folder);
    if (outcome.fallback) text += "\n" + std::string(Tr(lang, "report.fallback"));
    return text + "\n\n" + std::string(Tr(lang, "report.send"));
  }
  std::string text(Tr(lang, "report.failed"));
  if (!outcome.error.empty()) text += "\n" + outcome.error;
  if (!outcome.folder.empty()) text += "\n\n" + Fill(Tr(lang, "report.failed_logs"), "folder", outcome.folder);
  return text;
}

std::vector<ReportItem> Menu::ReportItems() const {
  switch (report_phase_) {
    case ReportPhase::kEdit:
      return {ReportItem::kKind, ReportItem::kText, ReportItem::kSave, ReportItem::kCancel};
    case ReportPhase::kSaving:
      return {ReportItem::kClose};
    case ReportPhase::kSaved:
    case ReportPhase::kFailed:
      if (report_outcome_.folder.empty()) return {ReportItem::kClose};
      return {ReportItem::kOpenFolder, ReportItem::kClose};
  }
  return {ReportItem::kClose};
}

void Menu::SetReportItem(ReportItem item) {
  const auto items = ReportItems();
  if (std::find(items.begin(), items.end(), item) != items.end()) {
    report_item_ = item;
  }
}

std::string Menu::ReportDescription() const {
  return settings_menu::ReportDescription(report_kind_, report_text_);
}

Effect Menu::OnReportDone(uint32_t serial, const ReportOutcome& outcome) {
  if (state_ != State::kReport || report_phase_ != ReportPhase::kSaving || serial != report_serial_) {
    return {Effect::kNone, "report " + std::to_string(serial) + " finished after its dialog closed"};
  }
  report_outcome_ = outcome;
  report_phase_ = outcome.saved ? ReportPhase::kSaved : ReportPhase::kFailed;
  if (outcome.saved) {  // it's in the file: the next report starts clean
    report_kind_ = 0;
    report_text_.clear();
  }
  report_item_ = outcome.folder.empty() ? ReportItem::kClose : ReportItem::kOpenFolder;
  return {Effect::kNone, outcome.saved ? "report saved" + std::string(outcome.fallback ? " (fallback folder)" : "")
                                       : "report failed"};
}

Effect Menu::HandleReport(Command command) {
  if (command == Command::kBack) {
    state_ = State::kBrowse;
    return {Effect::kNone, report_phase_ == ReportPhase::kSaving ? "report closed while saving" : "report closed"};
  }
  const auto items = ReportItems();
  auto at = std::find(items.begin(), items.end(), report_item_);
  if (at == items.end()) {
    report_item_ = items.front();
    at = items.begin();
  }
  const size_t index = static_cast<size_t>(at - items.begin());
  const size_t count = items.size();
  const size_t kinds = ReportKinds().size();
  switch (command) {
    case Command::kUp:
    case Command::kDown:
      report_item_ = items[(index + (command == Command::kDown ? 1 : count - 1)) % count];
      return {};
    case Command::kLeft:
    case Command::kRight: {
      const bool right = command == Command::kRight;
      if (report_item_ == ReportItem::kKind) {
        report_kind_ = (report_kind_ + (right ? 1 : kinds - 1)) % kinds;
        return {Effect::kNone, "report kind " + ReportKinds()[report_kind_]};
      }
      // The buttons sit side by side: Save / Cancel, Open folder / Close.
      if (report_item_ == ReportItem::kSave || report_item_ == ReportItem::kOpenFolder) {
        if (right && index + 1 < count) report_item_ = items[index + 1];
      } else if (report_item_ == ReportItem::kCancel || report_item_ == ReportItem::kClose) {
        if (!right && index > 0 && items[index - 1] != ReportItem::kText) report_item_ = items[index - 1];
      }
      return {};
    }
    case Command::kAccept:
      switch (report_item_) {
        case ReportItem::kKind:
          report_kind_ = (report_kind_ + 1) % kinds;
          return {Effect::kNone, "report kind " + ReportKinds()[report_kind_]};
        case ReportItem::kText:
          return {Effect::kEditText, "report text"};
        case ReportItem::kSave:
          ++report_serial_;
          report_phase_ = ReportPhase::kSaving;
          report_item_ = ReportItem::kClose;
          report_outcome_ = {};
          return {Effect::kSaveReport, "report save " + std::to_string(report_serial_)};
        case ReportItem::kOpenFolder:
          return {Effect::kOpenFolder, "report open folder"};
        case ReportItem::kCancel:
        case ReportItem::kClose:
          state_ = State::kBrowse;
          return {Effect::kNone, "report closed"};
      }
      return {};
    default:
      return {};
  }
}

Effect Menu::OnCaptured(std::optional<std::string> key) {
  if (state_ != State::kCapture) {
    return {};
  }
  state_ = State::kBrowse;
  const Row* row = Current();
  if (!row || row->control != Control::kBinding || !key || key->empty()) {
    return {Effect::kNone, "capture canceled"};
  }
  auto keys = SplitKeys(backend_.Get(row->setting));
  if (std::any_of(keys.begin(), keys.end(), [&key](const std::string& have) { return have == *key; })) {
    return {Effect::kNone, "capture: " + *key + " already bound here"};
  }
  keys.push_back(*key);
  return Set(row->setting, JoinKeys(keys));
}

std::string Menu::ValueText(const Row& row, Lang lang) const {
  switch (row.control) {
    case Control::kToggle:
      return std::string(
          Tr(lang, ParseBool(backend_.Get(row.setting)).value_or(false) ? "val.on" : "val.off"));
    case Control::kChoice: {
      const auto current = CurrentChoice(row);
      return current ? ChoiceLabel(row.choices[*current], lang) : backend_.Get(row.setting);
    }
    case Control::kSlider: {
      const double value = SliderValue(row);
      char buffer[48];
      switch (row.number) {
        case Number::kInt:
          std::snprintf(buffer, sizeof(buffer), "%.0f", value);
          break;
        case Number::kPercent: {
          const double shown =
              row.invert ? (row.max - value) / (row.max - row.min) : value;
          std::snprintf(buffer, sizeof(buffer), lang == Lang::kFrench ? "%.0f %%" : "%.0f%%",
                        shown * 100.0);
          break;
        }
        case Number::kDegrees:
          std::snprintf(buffer, sizeof(buffer), "%.0f°", value);
          break;
        case Number::kTimes:
          std::snprintf(buffer, sizeof(buffer), "%.2fx", value);
          break;
        case Number::kSensitivity:
          std::snprintf(buffer, sizeof(buffer), "%.4g", value);
          break;
      }
      return buffer;
    }
    case Control::kBinding: {
      std::string text;
      for (const std::string& key : SplitKeys(backend_.Get(row.setting))) {
        const std::string name = "key." + key;
        if (!text.empty()) text += "  /  ";
        text += HasString(name) ? std::string(Tr(lang, name)) : key;
      }
      return text.empty() ? std::string(Tr(lang, "val.unbound")) : text;
    }
    case Control::kAction:
      if (!row.setting.empty() && ParseBool(backend_.Get(row.setting)).value_or(false)) {
        return std::string(Tr(lang, "val.scheduled"));
      }
      return {};
    case Control::kAdvanced:
      return std::string(
          Tr(lang, show_advanced_[static_cast<size_t>(row.page)] ? "val.hide" : "val.show"));
  }
  return {};
}

Applies Menu::GetApplies(const Row& row) const {
  if (row.applies != Applies::kFromMode) {
    return row.applies;
  }
  for (const std::string& name : row.Settings()) {
    if (backend_.Has(name) && backend_.GetMode(name) != Mode::kNormal) {
      return Applies::kRestart;
    }
  }
  return Applies::kNow;
}

std::string Menu::AppliesText(const Row& row, Lang lang) const {
  if (row.control == Control::kAdvanced ||
      (row.control == Control::kAction && row.setting.empty())) {
    return {};
  }
  if (IsLocked(row)) {
    return std::string(Tr(lang, "tag.locked"));
  }
  switch (GetApplies(row)) {
    case Applies::kRestart:
      return std::string(Tr(lang, "tag.restart"));
    case Applies::kNextStart:
      return std::string(Tr(lang, "tag.next_start"));
    default:
      return {};
  }
}

bool Menu::DiffersFromDefault(const Row& row) const {
  if (row.control == Control::kAction || row.control == Control::kAdvanced) {
    return false;
  }
  for (const std::string& name : row.Settings()) {
    if (backend_.Has(name) && !SameValue(backend_.Get(name), backend_.Default(name))) {
      return true;
    }
  }
  return false;
}

bool Menu::IsLocked(const Row& row) const {
  for (const std::string& name : row.Settings()) {
    if (backend_.Has(name) && backend_.Locked(name)) {
      return true;
    }
  }
  return false;
}

int Menu::PendingCount() const {
  std::vector<std::string> seen;
  for (const Row& row : rows_) {
    // A Next start row's setting waits for the next start, not for a restart now, even when the
    // registry marks it restart-pending (eatlead.resume_on_launch).
    if (GetApplies(row) == Applies::kNextStart) {
      continue;
    }
    for (const std::string& name : row.Settings()) {
      if (std::find(seen.begin(), seen.end(), name) == seen.end() && backend_.Has(name) &&
          backend_.Pending(name)) {
        seen.push_back(name);
      }
    }
  }
  return static_cast<int>(seen.size());
}

// --- PadNav ------------------------------------------------------------------------------------

std::vector<Command> PadNav::Update(uint16_t buttons, int16_t lx, int16_t ly, double now_s) {
  std::vector<Command> commands;
  if (last_update_ >= 0.0 && now_s - last_update_ > kMaxPollGap) {
    next_repeat_ += now_s - last_update_ - kMaxPollGap;
  }
  last_update_ = now_s;
  const uint16_t pressed = static_cast<uint16_t>(buttons & ~previous_);
  previous_ = buttons;
  if (pressed & kA) commands.push_back(Command::kAccept);
  if (pressed & (kB | kStart | kBackButton)) commands.push_back(Command::kBack);
  if (pressed & kX) commands.push_back(Command::kAlt);
  if (pressed & kY) commands.push_back(Command::kDefault);
  if (pressed & kLb) commands.push_back(Command::kPrevPage);
  if (pressed & kRb) commands.push_back(Command::kNextPage);

  const int direction = Direction(buttons, lx, ly);
  constexpr Command kDirections[] = {Command::kUp, Command::kDown, Command::kLeft, Command::kRight};
  if (direction != held_direction_) {
    held_direction_ = direction;
    if (direction >= 0) {
      commands.push_back(kDirections[direction]);
      next_repeat_ = now_s + kRepeatDelay;
    }
  } else if (direction >= 0 && now_s >= next_repeat_) {
    commands.push_back(kDirections[direction]);
    next_repeat_ = now_s + kRepeatInterval;
  }
  return commands;
}

void PadNav::Reset(uint16_t buttons_held) {
  previous_ = buttons_held;
  held_direction_ = Direction(buttons_held, 0, 0);
  // A direction held while the menu opens does not repeat until it is pressed again.
  next_repeat_ = std::numeric_limits<double>::infinity();
}

}  // namespace eatlead::settings_menu
