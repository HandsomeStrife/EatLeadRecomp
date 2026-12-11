// eatlead - the PC Settings menu: registry backend, input isolation, drawing, key capture and
// restart. See eatlead_settings_menu.h and notes/settings-menu.md.

#include "eatlead_settings_menu.h"

#include "eatlead_dialog_ops.h"
#include "eatlead_game_options.h"
#include "eatlead_game_state.h"
#include "eatlead_kbm.h"
#include "eatlead_pad.h"
#include "eatlead_report_box.h"
#include "eatlead_quit.h"
#include "eatlead_settings_menu_logic.h"
#include "eatlead_strings.h"
#include "eatlead_title_defaults.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <eatlead_toml.h>

#include <rex/app/app.h>
#include <rex/assert.h>
#include <rex/hid/binding.h>
#include <rex/hid/input_system.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

namespace eatlead::settings_menu {

namespace {

SettingsMenuSettings g_settings;
std::atomic<int> g_save_slot{0};

using Clock = std::chrono::steady_clock;

double NowSeconds() {
  static const Clock::time_point start = Clock::now();
  return std::chrono::duration<double>(Clock::now() - start).count();
}

// --- The settings, as the menu sees them -------------------------------------------------------

// Set by the menu when vibration turns off; the pad filter stops the motors (StopRumble).
std::atomic<bool> g_stop_rumble{false};
void DebugStallUi();

class RegistryBackend final : public Backend {
 public:
  bool Has(std::string_view name) const override { return Find(name) != nullptr; }

  std::string Get(std::string_view name) const override {
    {
      std::lock_guard lock(mutex_);
      if (auto it = next_start_.find(std::string(name)); it != next_start_.end()) {
        return it->second;
      }
    }
    const rex::SettingBase* setting = Find(name);
    return setting ? setting->GetText() : std::string();
  }

  bool Set(std::string_view name, std::string_view text) override {
    rex::SettingBase* setting = Find(name);
    if (!setting || setting->GetLayer() == rex::SettingLayer::kLock) {
      return false;
    }
    if (GetMode(name) == Mode::kFrozen) {
      // The game holds it while it runs: kept, and written into the config file by SaveConfig, so
      // the next start loads it like any saved value (before the setting closes).
      if (!setting->Check(text)) {
        return false;
      }
      std::lock_guard lock(mutex_);
      if (SameValue(setting->GetText(), text)) {
        next_start_.erase(std::string(name));
      } else {
        next_start_[std::string(name)] = std::string(text);
      }
      return true;
    }
    auto set = setting->SetText(rex::SettingLayer::kRuntime, text);
    if (!set) {
      REXLOG_WARN("settings_menu: {} refused '{}': {}", name, text, set.error().GetDescription());
      return false;
    }
    if (name == "hid.vibration" && SameValue(text, "false")) {
      DebugStallUi();
      g_stop_rumble = true;  // the SDK zeroes the motors only on the game's next rumble call
    }
    return true;
  }

  std::string Default(std::string_view name) const override {
    for (const auto& [title_name, value] : kTitleSettingDefaults) {
      if (title_name == name) {
        return std::string(value);
      }
    }
    const rex::SettingBase* setting = Find(name);
    return setting ? setting->GetDefaultText() : std::string();
  }

  bool Reset(std::string_view name) override {
    rex::SettingBase* setting = Find(name);
    if (!setting) {
      return false;
    }
    const std::string ours = Default(name);
    const bool title_default = std::any_of(
        std::begin(kTitleSettingDefaults), std::end(kTitleSettingDefaults),
        [name](const auto& entry) { return entry.first == name; });
    if (GetMode(name) == Mode::kFrozen || title_default) {
      // The SDK's Reset would go to the SDK's default (review-sdk D3), so store ours instead. It is
      // then saved like a choice the player made; the port-only fallback the design describes.
      if (title_default && setting->GetLayer() == rex::SettingLayer::kTitle &&
          SameValue(setting->GetText(), ours)) {
        std::lock_guard lock(mutex_);
        next_start_.erase(std::string(name));
        return true;
      }
      return Set(name, ours);
    }
    auto reset = REX_SETTINGS().Reset(name);
    if (!reset) {
      REXLOG_WARN("settings_menu: reset of {} refused: {}", name, reset.error().GetDescription());
      return false;
    }
    return true;
  }

  Mode GetMode(std::string_view name) const override {
    const rex::SettingBase* setting = Find(name);
    if (!setting) {
      return Mode::kNormal;
    }
    switch (setting->GetConstraints().mode) {
      case rex::SettingMode::kRequiresRestart:
        return setting->IsFrozen() ? Mode::kFrozen : Mode::kRestart;
      case rex::SettingMode::kInitOnly:
      case rex::SettingMode::kLockedInGame:
        return Mode::kFrozen;
      default:
        return setting->IsFrozen() ? Mode::kFrozen : Mode::kNormal;
    }
  }

  bool Pending(std::string_view name) const override {
    {
      std::lock_guard lock(mutex_);
      if (next_start_.count(std::string(name))) {
        return true;
      }
    }
    const rex::SettingBase* setting = Find(name);
    return setting && setting->IsRestartPending();
  }

  bool Locked(std::string_view name) const override {
    const rex::SettingBase* setting = Find(name);
    return setting && setting->GetLayer() == rex::SettingLayer::kLock;
  }

  // The values kept for the next start, by setting name.
  std::map<std::string, std::string> NextStart() const {
    std::lock_guard lock(mutex_);
    return next_start_;
  }

 private:
  static rex::SettingBase* Find(std::string_view name) {
    auto found = REX_SETTINGS().Find(name);
    return found ? *found : nullptr;
  }

  mutable std::mutex mutex_;
  std::map<std::string, std::string> next_start_;
};

std::mutex g_mutex;  // guards g_menu, g_nav and the capture
RegistryBackend g_backend;
Menu g_menu(g_backend, Rows());

// Writes a value kept for the next start into the parsed config, typed like the registry writes it.
void PutValue(toml::table& root, const rex::SettingBase& setting, const std::string& text) {
  const std::string& name = setting.GetName();
  toml::table* table = &root;
  size_t start = 0;
  for (size_t dot = name.find('.'); dot != std::string::npos; dot = name.find('.', start)) {
    const std::string part = name.substr(start, dot - start);
    if (!table->get_as<toml::table>(part)) {
      table->insert_or_assign(part, toml::table());
    }
    table = table->get_as<toml::table>(part);
    start = dot + 1;
  }
  const std::string key = name.substr(start);
  switch (setting.GetType()) {
    case rex::SettingType::kBool:
      table->insert_or_assign(key, text == "true" || text == "1");
      break;
    case rex::SettingType::kI32:
    case rex::SettingType::kI64:
    case rex::SettingType::kU32:
    case rex::SettingType::kU64:
      table->insert_or_assign(key, static_cast<int64_t>(std::strtoll(text.c_str(), nullptr, 10)));
      break;
    case rex::SettingType::kF64:
      table->insert_or_assign(key, std::strtod(text.c_str(), nullptr));
      break;
    default:
      table->insert_or_assign(key, text);
      break;
  }
}

// Saves the config, then writes the values kept for the next start into it. Save leaves out a
// setting still at its default or title layer, which a held setting is, so they go in after it,
// at every save.
std::mutex g_save_mutex;  // the menu (UI or polling thread) and the game options' carry-over
void SaveConfig() {
  const std::filesystem::path file = REX_PATHS().config_file.Get();
  if (file.empty()) {
    return;
  }
  std::lock_guard save_lock(g_save_mutex);
  if (auto saved = REX_SETTINGS().Save(file); !saved) {
    REXLOG_WARN("settings_menu: cannot save {}: {}", file.string(), saved.error().GetDescription());
    return;
  }
  const auto kept = g_backend.NextStart();
  if (kept.empty()) {
    return;
  }
  toml::parse_result parsed = toml::parse_file(file.string());
  if (!parsed) {
    REXLOG_WARN("settings_menu: cannot read back {}: {}", file.string(),
                parsed.error().description());
    return;
  }
  toml::table root = std::move(parsed).table();
  for (const auto& [name, text] : kept) {
    auto setting = REX_SETTINGS().Find(name);
    if (setting) {
      PutValue(root, **setting, text);
      REXLOG_INFO("settings_menu: kept for the next start: {}={}", name, text);
    }
  }
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out << root << "\n";
  if (!out) {
    REXLOG_WARN("settings_menu: cannot write {}", file.string());
  }
}

// --- State shared by the polling thread (pad filter) and the UI thread (drawing, capture) -------

PadNav g_nav;
std::atomic<bool> g_open{false};
std::atomic<bool> g_draining{false};  // after closing: hold the pad until every button is up
std::atomic<uint16_t> g_last_buttons{0};
std::atomic<Lang> g_lang{Lang::kEnglish};
rex::ui::IUISystem* g_ui = nullptr;
rex::hid::IInputSystem* g_input = nullptr;
ImFont* g_font = nullptr;
std::atomic<bool> g_dialog_added{false};
std::unique_ptr<rex::hid::IKeyCapture> g_capture;  // UI thread
double g_capture_started = 0.0;
constexpr double kCaptureTimeout = 10.0;
size_t g_scroll_to = SIZE_MAX;
// Polls the capture on the UI thread every 50 ms while one runs, so it completes even when the
// panel is not drawn (headless) or drawn slowly.
std::atomic<bool> g_capture_pump{false};
void PollCapture();
std::atomic<int64_t> g_front_end_ms{-1};
std::atomic<bool> g_debug_opened{false};
std::atomic<bool> g_debug_commands_run{false};

// "Report a problem". The writer runs on a thread of its own and owns its job jointly with
// g_report_job, so a write still running when the dialog closes (or the game quits) touches nothing
// else; the pad filter or the panel collects its outcome.
struct ReportJob {
  uint32_t serial = 0;
  std::atomic<bool> done{false};
  ReportOutcome outcome;
};
ReportHooks g_report_hooks;                // set before the title launches
std::shared_ptr<ReportJob> g_report_job;   // g_mutex
std::array<char, 4096> g_report_buffer{};  // g_mutex: the text box's text
ReportBoxState g_report_box;               // UI thread: the text box (typing, focus)
std::atomic<bool> g_report_focus_text{false};
void StartReport();
void OpenReportFolder();

// The front end starts its attract movie after about a minute without input
// (HandleAttractTimeoutUpdate / UI_Var_AttractTimeout in its script). With the menu open the game
// sees an idle pad, so in the front end it gets a short right-stick nudge every 20 s, which the
// menus ignore and which resets that timeout (tested headless: no attract in 4 minutes with it,
// one after about a minute without it).
constexpr double kNudgeEvery = 20.0;
constexpr double kNudgeFor = 0.3;
constexpr int16_t kNudge = 23000;
double g_next_nudge = 0.0;  // polling thread

int64_t NowMs() {
  return static_cast<int64_t>(NowSeconds() * 1000.0);
}

// On the game's thread, from the pad filter: the SDK's read has released the input system's lock,
// as for the game's own rumble calls. Never on the UI thread (SetVibration takes that lock, and a
// reader holding it can wait for the UI thread) and never under g_mutex (the UI thread takes it to
// draw, and SetVibration can wait for the UI thread).
void StopRumble() {
  if (!g_stop_rumble.exchange(false) || !g_input) {
    return;
  }
  REX_ASSERT(!g_ui || !g_ui->IsUIThread(), "SetVibration on the UI thread can deadlock");
  for (u32 user = 0; user < 4; ++user) {
    (void)g_input->SetVibration(user, {});
  }
  REXLOG_INFO("settings_menu: vibration off, motors stopped");
}

// Test probe for the above: a UI thread stall at the moment vibration turns off, holding g_mutex
// as drawing the panel does (headless the panel is not drawn).
void DebugStallUi() {
  const i32 ms = g_settings.debug_ui_stall_ms.Get();
  if (ms > 0 && g_ui) {
    g_ui->PostTask([ms] {
      std::lock_guard lock(g_mutex);
      std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    });
  }
}

const char* PageKey(Page page) {
  constexpr const char* kKeys[] = {"page.display", "page.graphics", "page.audio",  "page.controls",
                                   "page.keys",    "page.gameplay", "page.updates"};
  const size_t index = static_cast<size_t>(page);
  return index < std::size(kKeys) ? kKeys[index] : "page.display";
}

// Runs a menu effect. g_mutex held.
void Apply(const Effect& effect, const char* source) {
  if (!effect.what.empty() || effect.kind != Effect::kNone) {
    REXLOG_INFO("settings_menu: {} -> {}", source, effect.what.empty() ? "-" : effect.what);
  }
  switch (effect.kind) {
    case Effect::kChanged:
      SaveConfig();
      break;
    case Effect::kStartCapture:
      if (g_ui) {
        g_ui->PostTask([] {
          std::lock_guard lock(g_mutex);
          if (g_menu.GetState() != State::kCapture || !g_input) {
            return;
          }
          // Cancel: Escape held, both triggers held, or the 10 s timeout. A pad B cannot cancel,
          // because a key bound to B reaches the pad filter as B.
          g_capture = g_input->CreateKeyCapture({});
          g_capture->Begin();
          g_capture_started = NowSeconds();
          REXLOG_INFO("settings_menu: capture started");
        });
        if (!g_capture_pump.exchange(true)) {
          std::thread([] {
            while (g_capture_pump.load()) {
              std::this_thread::sleep_for(std::chrono::milliseconds(50));
              if (!g_open.load()) {
                break;
              }
              g_ui->PostTask([] {
                std::lock_guard lock(g_mutex);
                PollCapture();
              });
              std::lock_guard lock(g_mutex);
              if (g_menu.GetState() != State::kCapture) {
                break;
              }
            }
            g_capture_pump = false;
          }).detach();
        }
      }
      break;
    case Effect::kRestart:
      SaveConfig();
      REXLOG_INFO("settings_menu: restarting the app ({} pending change(s))", g_menu.PendingCount());
      rex::app::RequestRestart();
      break;
    case Effect::kClosed:
      g_open = false;
      g_draining = true;
      REXLOG_INFO("settings_menu: closed");
      break;
    case Effect::kControllerLayout:
      g_open = false;
      g_draining = true;
      REXLOG_INFO("settings_menu: closed for the controller layout");
      game_options::StartControllerLayout();
      break;
    case Effect::kSaveReport:
      StartReport();
      break;
    case Effect::kEditText:
      g_report_focus_text = true;
      break;
    case Effect::kOpenFolder:
      OpenReportFolder();
      break;
    case Effect::kNone:
      break;
  }
}

void HandleCommand(Command command, const char* source) {
  // g_mutex held.
  g_menu.SetInLevel(game_state::InGameplayMap());
  if (g_menu.GetState() == State::kCapture && source[0] == 'p') {
    return;  // keys reach the pad filter as pad buttons while capturing; the capture owns them
  }
  const bool was_reporting = g_menu.GetState() == State::kReport;
  const Effect effect = g_menu.Handle(command);
  if (!was_reporting && g_menu.GetState() == State::kReport) {
    // The dialog opened: its box holds what was typed before a cancel (or the debug text: headless
    // runs can't type), and with the keyboard in use, typing goes straight in.
    const std::string debug_text = g_settings.debug_report_text.Get();
    if (!debug_text.empty()) g_menu.SetReportText(debug_text.substr(0, g_report_buffer.size() - 1));
    const std::string text = g_menu.GetReportText().substr(0, g_report_buffer.size() - 1);
    std::fill(g_report_buffer.begin(), g_report_buffer.end(), '\0');
    std::copy(text.begin(), text.end(), g_report_buffer.begin());
    g_report_focus_text = kbm::PromptsWantKbm();
  }
  if (effect.kind != Effect::kNone || !effect.what.empty()) {
    Apply(effect, CommandName(command));
  }
  g_scroll_to = g_menu.GetCursor();
}

// Starts writing the report on a thread of its own. g_mutex held.
void StartReport() {
  auto job = std::make_shared<ReportJob>();
  job->serial = g_menu.ReportSerial();
  g_report_job = job;
  const std::string description = g_menu.ReportDescription();
  const std::string folder = g_settings.debug_report_folder.Get();
  REXLOG_INFO("settings_menu: report {}: saving ({} bytes of description)", job->serial, description.size());
  try {
    std::thread([job, write = g_report_hooks.write, description, folder] {
      ReportOutcome outcome;
      try {
        if (write) {
          outcome = write(description, folder);
        } else {
          outcome.error = "Reports can't be written by this build";
        }
      } catch (const std::exception& e) {
        outcome = {};
        outcome.error = e.what();
      } catch (...) {
        outcome = {};
        outcome.error = "Unknown error";
      }
      job->outcome = std::move(outcome);
      job->done.store(true, std::memory_order_release);
    }).detach();
  } catch (const std::exception& e) {  // no thread: fail at once
    job->outcome.error = e.what();
    job->done.store(true, std::memory_order_release);
  }
}

// Takes a finished report's outcome into the dialog. g_mutex held. The pad filter and the panel
// both call it, so it lands headless too.
void CollectReport() {
  if (!g_report_job || !g_report_job->done.load(std::memory_order_acquire)) {
    return;
  }
  const auto job = std::move(g_report_job);
  g_report_job.reset();
  const ReportOutcome& outcome = job->outcome;
  if (outcome.saved) {
    REXLOG_INFO("settings_menu: report {}: saved {}{}", job->serial, outcome.file,
                outcome.fallback ? " in the fallback folder" : "");
  } else {
    REXLOG_WARN("settings_menu: report {}: not saved: {}", job->serial, outcome.error);
  }
  Apply(g_menu.OnReportDone(job->serial, outcome), "report writer");
}

// g_mutex held.
void OpenReportFolder() {
  const std::string folder = g_menu.ReportResult().folder;
  if (!g_report_hooks.open_folder || folder.empty()) {
    return;
  }
  try {
    std::thread([open = g_report_hooks.open_folder, folder] {
      try {
        if (!open(folder)) {
          REXLOG_WARN("settings_menu: report: couldn't open the folder");
        }
      } catch (...) {
      }
    }).detach();
  } catch (const std::exception&) {
  }
}

// eatlead_settings_menu.debug_ui_commands: the keyboard's path (KeyboardNav runs in the panel's
// Draw, which headless never runs), for tests. Fires once the pad has put the cursor on the row, so
// a test needs no timing. Polling thread.
void DebugUiCommands() {
  const std::string spec = g_settings.debug_ui_commands.Get();
  const size_t colon = spec.find(':');
  if (g_debug_commands_run || colon == std::string::npos || !g_ui) {
    return;
  }
  {
    std::lock_guard lock(g_mutex);
    const Row* row = g_menu.Current();
    if (!row || row->label != spec.substr(0, colon)) {
      return;
    }
  }
  g_debug_commands_run = true;
  std::vector<Command> commands;
  for (const std::string& name : SplitKeys(spec.substr(colon + 1))) {
    for (uint8_t i = 0; i <= static_cast<uint8_t>(Command::kNextPage); ++i) {
      if (name == CommandName(static_cast<Command>(i))) {
        commands.push_back(static_cast<Command>(i));
      }
    }
  }
  REXLOG_INFO("settings_menu: debug: {} command(s) on the UI thread", commands.size());
  g_ui->PostTask([commands] {
    std::lock_guard lock(g_mutex);
    for (Command command : commands) {
      if (g_open.load()) {
        HandleCommand(command, "keyboard");
      }
    }
  });
}

// --- Input isolation ---------------------------------------------------------------------------

// Last in the pad filter chain (after autoplay, the keyboard and mouse layer and the glyphs), so
// it sees every pad press, keys included. While the panel is open the game gets an idle pad.
void MenuPadFilter(uint32_t user, pad::Gamepad& pad, bool& connected) {
  if (user != 0) {
    return;
  }
  g_last_buttons.store(pad.buttons, std::memory_order_relaxed);

  // Debug opener: a while after the front end loads.
  const i32 after = g_settings.debug_open_after_s.Get();
  const int64_t front_end = g_front_end_ms.load();
  if (after > 0 && front_end >= 0 && !g_debug_opened.load() &&
      NowMs() - front_end >= static_cast<int64_t>(after) * 1000) {
    g_debug_opened = true;
    Open(Origin::kDebug);
  }

  if (g_open.load()) {
    DebugUiCommands();
  }
  // A change from the keyboard or the mouse (UI thread) raises the flag too, and the panel can
  // close before this poll, so the stop is taken before the early return.
  StopRumble();
  if (!g_open.load() && !g_draining.load()) {
    return;
  }
  if (g_open.load()) {
    {
      std::lock_guard lock(g_mutex);
      CollectReport();
      for (Command command : g_nav.Update(pad.buttons, pad.lx, pad.ly, NowSeconds())) {
        HandleCommand(command, "pad");
      }
    }
    StopRumble();
  } else if (pad.buttons == 0 && pad.left_trigger < 30 && pad.right_trigger < 30) {
    g_draining = false;  // everything released: the game gets the pad again from the next poll
  }
  // The game sees a connected, idle pad.
  pad = pad::Gamepad{};
  (void)connected;
  if (g_open.load() && !game_state::InGameplayMap()) {
    const double now = NowSeconds();
    if (now >= g_next_nudge) {
      g_next_nudge = now + kNudgeEvery;
    } else if (now < g_next_nudge - kNudgeEvery + kNudgeFor) {
      pad.rx = kNudge;  // the nudge, for its first kNudgeFor seconds
    }
  }
}

// Two ShowDialog ops open the panel instead of what they show, and the game shows nothing, so the
// menu behind stays up with the row focused:
// - the "PC Settings" row in the game's Options (served with the quit menu data);
// - the game's Options dialog itself (DG_Options, from the main menu's and the pause menu's Options
//   rows): PC Settings holds its settings (eatlead_game_options.h), unless the player chose the
//   game's own screen.
bool OnOptionsRow(dialog_ops::Kind kind, u32 op, PPCContext& ctx, u8* base) {
  if (kind == dialog_ops::Kind::kHide) {
    game_options::OnDialogHidden(ctx, base, op);  // the Controller Layout walk's guard follows the screens closing
    return false;
  }
  if (op == 0) {
    return false;
  }
  if (op == quit::PcSettingsOp()) {
    Open(Origin::kOptionsRow);
    return true;
  }
  const game_options::DialogName name = game_options::ClassifyDialog(game_options::OpText(ctx, base, op));
  const bool for_the_walk = game_options::OnDialogShown(name);
  if (name != game_options::DialogName::kOptions || for_the_walk || !game_options::ShouldReplaceOptions()) {
    return false;
  }
  Open(Origin::kGameOptions);
  return true;
}

void OnMap(const std::string& map) {
  if (map == "maps\\ce314ea5f3f1f99e.map") {
    g_front_end_ms = NowMs();
  }
}

// --- Drawing -----------------------------------------------------------------------------------

constexpr ImVec4 kPanel{0.13f, 0.085f, 0.06f, 0.97f};
constexpr ImVec4 kBorder{0.62f, 0.58f, 0.52f, 1.0f};
constexpr ImVec4 kPlate{0.24f, 0.155f, 0.105f, 1.0f};
constexpr ImVec4 kPlateFocus{0.93f, 0.86f, 0.70f, 1.0f};
constexpr ImVec4 kText{0.93f, 0.90f, 0.85f, 1.0f};
constexpr ImVec4 kTextDark{0.16f, 0.10f, 0.06f, 1.0f};
constexpr ImVec4 kTextDim{0.62f, 0.56f, 0.50f, 1.0f};
constexpr ImVec4 kAmber{1.0f, 0.76f, 0.33f, 1.0f};

ImU32 Color(const ImVec4& c) {
  return ImGui::ColorConvertFloat4ToU32(c);
}

// The label of a pad button as the player knows it: the pad letter, or in keyboard and mouse mode
// the first key bound to it. Back is shown on START's key (Escape), which closes the menu like B.
std::string ButtonLabel(const char* binding, const char* pad_letter) {
  if (!kbm::PromptsWantKbm()) {
    return pad_letter;
  }
  const auto keys = SplitKeys(g_backend.Get(std::string("eatlead_keys.") + binding));
  if (keys.empty()) {
    if (g_backend.Get("eatlead_kbm.shift") == binding) return "Shift";
    if (g_backend.Get("eatlead_kbm.ctrl") == binding) return "Ctrl";
    if (g_backend.Get("eatlead_kbm.alt") == binding) return "Alt";
    return pad_letter;
  }
  const std::string name = "key." + keys[0];
  return HasString(name) ? std::string(Tr(g_lang, name)) : keys[0];
}

void Prompt(ImDrawList* draw, ImVec2& at, float size, const std::string& button,
            std::string_view text) {
  const ImVec2 button_size = ImGui::CalcTextSize(button.c_str());
  const float pad = size * 0.25f;
  draw->AddRectFilled(at, ImVec2(at.x + button_size.x + pad * 2, at.y + size * 1.15f),
                      Color(kPlateFocus), size * 0.2f);
  draw->AddText(ImVec2(at.x + pad, at.y + size * 0.05f), Color(kTextDark), button.c_str());
  at.x += button_size.x + pad * 3;
  const std::string label(text);
  draw->AddText(at, Color(kText), label.c_str());
  at.x += ImGui::CalcTextSize(label.c_str()).x + size * 1.2f;
}

void PollCapture() {
  // UI thread, g_mutex held.
  if (!g_capture) {
    return;
  }
  if (g_menu.GetState() != State::kCapture) {
    g_capture.reset();
    return;
  }
  std::optional<std::string> key;
  bool done = false;
  if (auto source = g_capture->Poll()) {
    done = true;
    if (source->type == rex::InputSourceType::kKey || source->type == rex::InputSourceType::kMouseWheel) {
      key = g_input->InputSourceToString(*source);
    }
  } else if (g_capture->WasCanceled() || NowSeconds() - g_capture_started > kCaptureTimeout) {
    done = true;
  }
  if (done) {
    g_capture.reset();
    Apply(g_menu.OnCaptured(key), key ? "capture" : "capture canceled");
  }
}

// Keyboard navigation when the keyboard and mouse layer is off (it otherwise turns the keys into
// pad buttons, which the pad filter reads).
void KeyboardNav() {
  if (g_backend.Get("eatlead_kbm.mode") != "pad" || g_menu.GetState() == State::kCapture) {
    return;
  }
  struct Key {
    ImGuiKey key;
    Command command;
  };
  constexpr Key kKeys[] = {
      {ImGuiKey_UpArrow, Command::kUp},       {ImGuiKey_DownArrow, Command::kDown},
      {ImGuiKey_LeftArrow, Command::kLeft},   {ImGuiKey_RightArrow, Command::kRight},
      {ImGuiKey_Enter, Command::kAccept},     {ImGuiKey_Space, Command::kAccept},
      {ImGuiKey_Escape, Command::kBack},      {ImGuiKey_Delete, Command::kDefault},
      {ImGuiKey_PageUp, Command::kPrevPage},  {ImGuiKey_PageDown, Command::kNextPage},
  };
  for (const Key& key : kKeys) {
    if (ImGui::IsKeyPressed(key.key, true)) {
      HandleCommand(key.command, "keyboard");
    }
  }
}

class Panel final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& io) override {
    std::lock_guard lock(g_mutex);
    if (!g_open.load()) {
      g_dialog_added = false;
      return false;
    }
    if (!logged_) {
      logged_ = true;
      REXLOG_INFO("settings_menu: panel drawn ({}x{})", io.DisplaySize.x, io.DisplaySize.y);
    }
    // The keys drive the menu through the keyboard and mouse layer, which sees them only when
    // ImGui does not claim the keyboard (a focused ImGui window would mark them handled). Typing
    // in the report's box is the exception: those keys are text, and must not press buttons.
    CollectReport();
    // The box is drawn only on the dialog's first page: anywhere else nothing types (a mouse click
    // on Save while typing moves on with the box still flagged).
    if (g_menu.GetState() != State::kReport || g_menu.GetReportPhase() != ReportPhase::kEdit) {
      g_report_box.typing = false;
    }
    if (!g_report_box.typing) {
      ImGui::SetNextFrameWantCaptureKeyboard(false);
    }
    PollCapture();
    if (!g_report_box.typing) {
      KeyboardNav();
    }
    if (!g_open.load()) {
      g_dialog_added = false;
      return false;
    }
    const Lang lang = g_lang.load();
    const float w = io.DisplaySize.x;
    const float h = io.DisplaySize.y;
    const float size = std::max(13.0f, h * 0.026f);

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0.55f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    constexpr ImGuiWindowFlags kBackdrop = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                                           ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::Begin("##eatlead_settings_backdrop", nullptr, kBackdrop);
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    const ImVec2 panel_size(std::min(w * 0.78f, h * 1.55f), h * 0.84f);
    ImGui::SetNextWindowPos(ImVec2((w - panel_size.x) * 0.5f, (h - panel_size.y) * 0.5f));
    ImGui::SetNextWindowSize(panel_size);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, kPanel);
    ImGui::PushStyleColor(ImGuiCol_Border, kBorder);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0.2f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, kPlate);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, std::max(2.0f, h * 0.004f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(size * 1.2f, size));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(size * 0.5f, size * 0.22f));
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoNav;
    const bool reporting = g_menu.GetState() == State::kReport;
    if (ImGui::Begin("##eatlead_settings", nullptr, kFlags)) {
      ImGui::PushFont(g_font, size);
      // Under the report dialog the panel shows but takes no clicks.
      ImGui::BeginDisabled(reporting);
      DrawHeader(lang, size);
      DrawRows(lang, size, panel_size);
      DrawFooter(lang, size);
      ImGui::EndDisabled();
      DrawOverlay(lang, size, w, h);
      ImGui::PopFont();
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(5);
    if (reporting) {
      DrawReport(lang, size, w, h);
    }
    return true;
  }

  void OnClose() override { g_dialog_added = false; }

 private:
  void DrawHeader(Lang lang, float size) {
    ImGui::PushFont(g_font, size * 1.5f);
    ImGui::TextColored(kText, "%s", std::string(Tr(lang, "title")).c_str());
    ImGui::PopFont();
    // Page tabs: LB / RB, or a click.
    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (size_t i = 0; i < static_cast<size_t>(Page::kCount); ++i) {
      const Page page = static_cast<Page>(i);
      const std::string label(Tr(lang, PageKey(page)));
      const ImVec2 text = ImGui::CalcTextSize(label.c_str());
      const ImVec2 at = ImGui::GetCursorScreenPos();
      const ImVec2 box(text.x + size, text.y + size * 0.4f);
      const bool current = g_menu.GetPage() == page;
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::InvisibleButton("tab", box)) {
        g_menu.SetPage(page);
      }
      ImGui::PopID();
      draw->AddRectFilled(at, ImVec2(at.x + box.x, at.y + box.y), Color(current ? kPlateFocus : kPlate));
      draw->AddText(ImVec2(at.x + size * 0.5f, at.y + size * 0.2f), Color(current ? kTextDark : kText),
                    label.c_str());
      ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::Dummy(ImVec2(0, size * 0.3f));
  }

  void DrawRows(Lang lang, float size, ImVec2 panel_size) {
    const float footer = size * 5.2f;
    const float height = std::max(size * 4, ImGui::GetContentRegionAvail().y - footer);
    ImGui::BeginChild("##rows", ImVec2(0, height), ImGuiChildFlags_None);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const auto visible = g_menu.Visible();
    const float row_h = size * 1.75f;
    const float width = ImGui::GetContentRegionAvail().x;
    const float value_x = width * 0.50f;
    for (size_t i = 0; i < visible.size(); ++i) {
      const Row& row = *visible[i];
      const bool focused = i == g_menu.GetCursor();
      const bool locked = g_menu.IsLocked(row);
      const ImVec2 at = ImGui::GetCursorScreenPos();
      ImGui::PushID(static_cast<int>(i));
      // Click: point at the row; a second click on the focused row (or a click on an arrow) acts.
      if (ImGui::InvisibleButton("row", ImVec2(width, row_h))) {
        const float x = ImGui::GetIO().MousePos.x - at.x;
        if (!focused) {
          g_menu.SetCursor(i);
        } else if (row.control == Control::kChoice || row.control == Control::kSlider) {
          HandleCommand(x < value_x + size * 1.5f ? Command::kLeft : Command::kRight, "mouse");
        } else {
          HandleCommand(Command::kAccept, "mouse");
        }
      }
      if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && focused) {
        HandleCommand(Command::kDefault, "mouse");
      }
      ImGui::PopID();
      if (g_scroll_to == i) {
        ImGui::SetScrollHereY(0.5f);
        g_scroll_to = SIZE_MAX;
      }
      const ImVec4 plate = focused ? kPlateFocus : kPlate;
      const ImVec4 text = locked ? kTextDim : (focused ? kTextDark : kText);
      // The game's plates: a slanted right end.
      const ImVec2 a = at, b(at.x + width, at.y + row_h - size * 0.15f);
      draw->AddRectFilled(a, ImVec2(b.x - size, b.y), Color(plate));
      draw->AddTriangleFilled(ImVec2(b.x - size, a.y), ImVec2(b.x, a.y), ImVec2(b.x - size, b.y),
                              Color(plate));
      const float text_y = at.y + (row_h - size) * 0.45f;
      std::string label(Tr(lang, row.label));
      if (row.control == Control::kAdvanced) label = "> " + label;
      if (g_menu.DiffersFromDefault(row)) label = "• " + label;
      draw->AddText(ImVec2(at.x + size * 0.6f, text_y), Color(text), label.c_str());

      std::string value = g_menu.ValueText(row, lang);
      if (row.control == Control::kChoice || row.control == Control::kToggle) {
        value = "<  " + value + "  >";
      }
      if (row.control == Control::kSlider) {
        // A bar like the game's sliders, then the number.
        const double v = std::strtod(g_backend.Get(row.setting).c_str(), nullptr);
        double t = row.log_scale ? std::log(v / row.min) / std::log(row.max / row.min)
                                 : (v - row.min) / (row.max - row.min);
        if (row.invert) t = 1.0 - t;
        t = std::clamp(t, 0.0, 1.0);
        const float bx = at.x + value_x, bw = width * 0.24f, by = text_y + size * 0.3f;
        draw->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + size * 0.4f), Color(ImVec4(0, 0, 0, 0.45f)));
        draw->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw * static_cast<float>(t), by + size * 0.4f),
                            Color(focused ? kTextDark : kAmber));
        draw->AddText(ImVec2(bx + bw + size * 0.6f, text_y), Color(text), value.c_str());
      } else {
        draw->AddText(ImVec2(at.x + value_x, text_y), Color(text), value.c_str());
      }
      const std::string tag = g_menu.AppliesText(row, lang);
      if (!tag.empty()) {
        ImGui::PushFont(g_font, size * 0.8f);
        const float tw = ImGui::CalcTextSize(tag.c_str()).x;
        draw->AddText(ImVec2(at.x + width - size * 1.6f - tw, text_y + size * 0.12f),
                      Color(focused ? kTextDark : kAmber), tag.c_str());
        ImGui::PopFont();
      }
    }
    ImGui::EndChild();
    (void)panel_size;
  }

  void DrawFooter(Lang lang, float size) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const Row* row = g_menu.Current();
    // The help line.
    std::string help = row ? std::string(Tr(lang, g_menu.IsLocked(*row) ? "help.locked" : row->help)) : "";
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(kTextDim, "%s", help.c_str());
    ImGui::PopTextWrapPos();
    // The restart banner.
    const int pending = g_menu.PendingCount();
    if (pending > 0) {
      const std::string banner = Fill(Tr(lang, "banner.pending"), "n", std::to_string(pending));
      ImGui::TextColored(kAmber, "%s", banner.c_str());
      ImGui::SameLine();
      const std::string button = "[" + ButtonLabel("x", "X") + "] " + std::string(Tr(lang, "prompt.restart"));
      ImGui::PushStyleColor(ImGuiCol_Text, kAmber);
      if (ImGui::SmallButton(button.c_str())) {
        HandleCommand(Command::kAlt, "mouse");
      }
      ImGui::PopStyleColor();
    }
    // Button prompts, like the game's footer.
    ImVec2 at = ImGui::GetCursorScreenPos();
    at.y += size * 0.3f;
    const bool binding = row && row->control == Control::kBinding;
    Prompt(draw, at, size, ButtonLabel("a", "A"),
           Tr(lang, binding ? "prompt.add_key" : "prompt.select"));
    Prompt(draw, at, size, ButtonLabel("start", "B"), Tr(lang, "prompt.back"));
    Prompt(draw, at, size, ButtonLabel("y", "Y"), Tr(lang, "prompt.default"));
    if (binding) {
      Prompt(draw, at, size, ButtonLabel("x", "X"), Tr(lang, "prompt.remove_key"));
    }
    Prompt(draw, at, size, ButtonLabel("lb", "LB") + " / " + ButtonLabel("rb", "RB"),
           Tr(lang, "prompt.page"));
    ImGui::Dummy(ImVec2(0, size * 1.6f));
  }

  void DrawOverlay(Lang lang, float size, float w, float h) {
    std::string text;
    switch (g_menu.GetState()) {
      case State::kCapture: {
        const Row* row = g_menu.Current();
        text = Fill(Tr(lang, "capture.title"), "action", row ? Tr(lang, row->label) : "") + "\n\n" +
               std::string(Tr(lang, "capture.hint"));
        break;
      }
      case State::kConfirmRestart:
        text = Tr(lang, "confirm.restart_level");
        break;
      case State::kConfirmResetPage:
        text = Tr(lang, "confirm.reset_page");
        break;
      case State::kConfirmResetAll:
        text = Tr(lang, "confirm.reset_all");
        break;
      case State::kConfirmRollback:
        text = Tr(lang, "confirm.rollback");
        // Older versions know nothing of save slots: they play user\, Save 1.
        if (g_save_slot.load() > 1) text += "\n\n" + std::string(Tr(lang, "slots.rollback_note"));
        break;
      default:
        return;
    }
    const bool confirm = g_menu.GetState() != State::kCapture;
    if (confirm) {
      text += "\n\n[" + ButtonLabel("a", "A") + "] " + std::string(Tr(lang, "prompt.yes")) + "      [" +
              ButtonLabel("start", "B") + "] " + std::string(Tr(lang, "prompt.no"));
    }
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    const float box_w = std::min(w * 0.5f, h * 1.0f);
    const ImVec2 text_size = ImGui::CalcTextSize(text.c_str(), nullptr, false, box_w - size * 2);
    const ImVec2 a((w - box_w) * 0.5f, (h - text_size.y) * 0.5f - size);
    const ImVec2 b(a.x + box_w, a.y + text_size.y + size * 2);
    draw->AddRectFilled(a, b, Color(kPanel));
    draw->AddRect(a, b, Color(kAmber), 0.0f, 0, std::max(2.0f, h * 0.003f));
    draw->AddText(g_font, size, ImVec2(a.x + size, a.y + size), Color(kText), text.c_str(), nullptr,
                  box_w - size * 2);
  }

  // A plate like the menu's rows: the label, and the value at the right. A click points at it and
  // acts, as A would.
  void ReportPlate(ImDrawList* draw, ReportItem item, const std::string& label, const std::string& value,
                   float width, float size) {
    const bool focused = g_menu.GetReportItem() == item;
    const float row_h = size * 1.75f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::PushID(static_cast<int>(item));
    if (ImGui::InvisibleButton("plate", ImVec2(width, row_h))) {
      g_menu.SetReportItem(item);
      HandleCommand(item == ReportItem::kKind ? Command::kRight : Command::kAccept, "mouse");
    }
    ImGui::PopID();
    const ImVec2 b(at.x + width, at.y + row_h - size * 0.15f);
    draw->AddRectFilled(at, ImVec2(b.x - size, b.y), Color(focused ? kPlateFocus : kPlate));
    draw->AddTriangleFilled(ImVec2(b.x - size, at.y), ImVec2(b.x, at.y), ImVec2(b.x - size, b.y),
                            Color(focused ? kPlateFocus : kPlate));
    const float text_y = at.y + (row_h - size) * 0.45f;
    const ImU32 text = Color(focused ? kTextDark : kText);
    draw->AddText(ImVec2(at.x + size * 0.6f, text_y), text, label.c_str());
    if (!value.empty()) {
      draw->AddText(ImVec2(at.x + width * 0.5f, text_y), text, value.c_str());
    }
  }

  void DrawReport(Lang lang, float size, float w, float h) {
    const float box_w = std::min(w * 0.66f, h * 1.25f);
    ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(box_w, 0), ImVec2(box_w, h * 0.95f));
    ImGui::SetNextWindowFocus();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, kPanel);
    ImGui::PushStyleColor(ImGuiCol_Border, kAmber);
    ImGui::PushStyleColor(ImGuiCol_Text, kText);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0.45f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, std::max(2.0f, h * 0.003f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(size * 1.2f, size));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(size * 0.5f, size * 0.3f));
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysAutoResize;
    if (ImGui::Begin("##eatlead_report", nullptr, kFlags)) {
      ImGui::PushFont(g_font, size);
      ImDrawList* draw = ImGui::GetWindowDrawList();
      const float width = box_w - size * 2.4f;
      const auto tr = [lang](std::string_view key) { return std::string(Tr(lang, key)); };
      ImGui::PushFont(g_font, size * 1.3f);
      ImGui::TextUnformatted(tr("report.title").c_str());
      ImGui::PopFont();
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
      bool typing = false;
      const ReportPhase phase = g_menu.GetReportPhase();
      if (phase == ReportPhase::kEdit) {
        const size_t kind = g_menu.GetReportKind();
        ReportPlate(draw, ReportItem::kKind, tr("report.kind_label"),
                    "<  " + tr("report.kind." + ReportKinds()[kind]) + "  >", width, size);
        ImGui::TextColored(g_menu.GetReportItem() == ReportItem::kText ? kAmber : kText, "%s",
                           tr("report.text_label").c_str());
        if (g_report_focus_text.exchange(false)) {
          g_report_box.focus = true;
        }
        const ReportBoxFrame box =
            ReportTextBox(g_report_buffer.data(), g_report_buffer.size(), ImVec2(width, size * 5.0f), g_report_box);
        if (box.changed) {
          g_menu.SetReportText(g_report_buffer.data());
        }
        typing = g_report_box.typing;
        if (box.ended) {
          // Esc or Tab: done typing, the text kept. The cursor goes to Save; a second Esc (now the
          // menu's own back) leaves the dialog, which keeps the text for its next open.
          g_menu.SetReportItem(ReportItem::kSave);
        }
        if (ImGui::IsItemActivated()) {
          g_menu.SetReportItem(ReportItem::kText);
        }
        if (g_menu.GetReportItem() == ReportItem::kText && !typing) {
          draw->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), Color(kAmber), 0.0f, 0,
                        std::max(2.0f, h * 0.003f));
        }
        ImGui::TextColored(kTextDim, "%s", tr("report.text_hint").c_str());
        ImGui::Spacing();
        ImGui::TextColored(kTextDim, "%s", tr("report.includes").c_str());
        for (const char* key : {"report.inc.text", "report.inc.pc", "report.inc.settings", "report.inc.logs"}) {
          ImGui::TextColored(kTextDim, "  •  %s", tr(key).c_str());
        }
        ImGui::TextColored(kTextDim, "%s", tr("report.privacy").c_str());
        ImGui::Spacing();
        const float half = (width - size * 0.5f) * 0.5f;
        ReportPlate(draw, ReportItem::kSave, tr("report.save"), "", half, size);
        ImGui::SameLine();
        ReportPlate(draw, ReportItem::kCancel, tr("report.cancel"), "", half, size);
      } else if (phase == ReportPhase::kSaving) {
        ImGui::TextUnformatted(tr("report.saving").c_str());
        ImGui::Spacing();
        ReportPlate(draw, ReportItem::kClose, tr("report.close"), "", width * 0.5f, size);
      } else {
        ImGui::TextUnformatted(ReportResultText(g_menu.ReportResult(), lang).c_str());
        ImGui::Spacing();
        const auto items = g_menu.ReportItems();
        const float half = (width - size * 0.5f) * 0.5f;
        for (size_t i = 0; i < items.size(); ++i) {
          if (i > 0) ImGui::SameLine();
          ReportPlate(draw, items[i], tr(items[i] == ReportItem::kOpenFolder ? "report.open_folder" : "report.close"),
                      "", half, size);
        }
      }
      ImGui::PopTextWrapPos();
      // Button prompts.
      ImVec2 at = ImGui::GetCursorScreenPos();
      at.y += size * 0.3f;
      Prompt(draw, at, size, ButtonLabel("a", "A"), tr("prompt.select"));
      Prompt(draw, at, size, ButtonLabel("start", "B"), tr("prompt.back"));
      ImGui::Dummy(ImVec2(width, size * 1.6f));
      ImGui::PopFont();
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(4);
  }

  bool logged_ = false;
};

std::filesystem::path FindFont() {
  std::vector<std::filesystem::path> candidates;
#ifdef _WIN32
  if (const char* windir = std::getenv("WINDIR")) {
    for (const char* name : {"segoeuib.ttf", "arialbd.ttf", "tahomabd.ttf", "verdanab.ttf"}) {
      candidates.push_back(std::filesystem::path(windir) / "Fonts" / name);
    }
  }
#endif
  for (const char* path : {"/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                           "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
                           "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf"}) {
    candidates.emplace_back(path);
  }
  for (const auto& path : candidates) {
    std::error_code error;
    if (std::filesystem::is_regular_file(path, error)) {
      return path;
    }
  }
  return {};
}

}  // namespace

SettingsMenuSettings& Settings() {
  return g_settings;
}

void SaveSettings() {
  SaveConfig();
}

std::string PromptKey(const char* binding, const char* pad_letter) {
  return ButtonLabel(binding, pad_letter);
}

Lang Language() {
  return g_lang.load();
}

void SetSaveSlot(int slot) { g_save_slot = slot; }

void SetRollbackAvailable(bool available) {
  std::lock_guard lock(g_mutex);
  g_menu.SetRollbackAvailable(available);
}

void SetReportHooks(ReportHooks hooks) {
  std::lock_guard lock(g_mutex);
  g_report_hooks = std::move(hooks);
}

void InitUi(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input) {
  g_ui = &ui;
  g_input = &input;
  const std::filesystem::path font = FindFont();
  if (!font.empty()) {
    g_font = ui.GetFonts().AddFontFromFileTTF(font.string().c_str(), 26.0f);
  }
}

rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) {
  g_lang = LangFromXLanguage(static_cast<int>(title.GetUserLanguage()));
  pad::AddFilter(MenuPadFilter);
  game_state::AddMapCallback(OnMap);
  dialog_ops::AddListener(OnOptionsRow);
  REXLOG_INFO("settings_menu: ready, language {}", LangCode(g_lang));
  return {};
}

void Open(Origin origin) {
  {
    std::lock_guard lock(g_mutex);
    if (g_open.load()) {
      return;
    }
    g_menu.SetLayoutAvailable(origin == Origin::kGameOptions);
    g_menu.Open();
    g_nav.Reset(g_last_buttons.load());
    g_open = true;
    g_draining = false;
    g_debug_commands_run = false;
    REXLOG_INFO("settings_menu: opened ({}), page {}, language {}",
                origin == Origin::kDebug        ? "debug"
                : origin == Origin::kOptionsRow ? "Options row"
                                                : "the game's Options",
                PageKey(g_menu.GetPage()),
                LangCode(g_lang));
  }
  if (g_ui && !g_dialog_added.exchange(true)) {
    g_ui->PostTask([] { g_ui->AddDialog(std::make_unique<Panel>()); });
  }
}

bool IsOpen() {
  return g_open.load(std::memory_order_relaxed);
}

}  // namespace eatlead::settings_menu
