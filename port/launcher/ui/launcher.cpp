// eatlead launcher - startup flow

#include "launcher.h"

#include <rex/gpu/graphics_system.h>
#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/platform/file.h>
#include <rex/kernel/title_paths.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ui/ui_system.h>

#include "core/install_state.h"
#include "core/game_finder.h"
#include "core/open_url.h"
#include "core/preflight.h"
#include "core/report.h"
#include "core/uninstall.h"
#include "core/paths.h"
#include "core/save_slots.h"
#include "core/shader_prep_job.h"
#include "core/slot_picker.h"
#include "core/wizard_model.h"
#include "damage_notice_dialog.h"
#include "eatlead_cursor.h"
#include "eatlead_cursor_logic.h"
#include "disc_icon.h"
#include "launcher_settings.h"
#include "launcher_window.h"
#include "precompile_screen.h"
#include "shader_prep_dialog.h"
#include "slot_picker_dialog.h"
#include "update_flow.h"
#include "wizard_dialog.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <future>
#include <optional>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <dbt.h>
#include <shobjidl.h>
#endif

namespace eatlead::launcher {

namespace {

/** The save slot Configure pointed app.user_root at, before the SDK froze it. */
SlotStart g_slot_start;

/**
 * Tells the player why the game won't start, before any window or log exists: a message box on
 * Windows (none headless, where nobody could close it) and stderr.
 */
void ShowDataFolderRefusal(const std::string& error, bool headless) {
  const std::string message = std::format(
      "Eat Lead can't start: {}.\n\nRecomp Launcher normally makes this folder before it starts the "
      "game. Nothing was written or moved. Start the game from Recomp Launcher again, or check the "
      "launch options for RECOMPLAUNCHER_DATA.",
      error);
  std::fprintf(stderr, "eatlead: %s\n", message.c_str());
#ifdef _WIN32
  if (headless) return;
  const std::wstring wide = PathFromUtf8(message).wstring();
  // No window of ours exists yet to own it, and another process's window mustn't. Topmost, and
  // brought forward, so a launcher in full screen (Big Picture) can't hide it.
  MessageBoxW(nullptr, wide.c_str(), L"Eat Lead", MB_OK | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
#else
  (void)headless;
#endif
}

}  // namespace

LauncherPaths CurrentPaths() {
  const fs::path exe_dir = rex::platform::GetExecutableFolder();
  // The launcher's variables are read once, and a data folder is checked once per run: its check
  // writes a test file, and a moment's refusal (a virus scanner) mid-run mustn't empty the paths.
  static const RecompLauncherEnv launcher = RecompLauncherEnv::FromProcess();
  static const bool has_data = launcher.data && !launcher.data->empty();
  static const LauncherPaths with_data = has_data ? ResolvePaths(exe_dir, launcher) : LauncherPaths{};
  LauncherPaths paths = has_data ? with_data : ResolvePaths(exe_dir, launcher);
  // Main refuses to start; nothing may fall back to the exe folder meanwhile.
  if (!paths.data_error.empty()) return paths;
  std::error_code ec;
  // The launcher's data folder wins over an eatlead.toml next to the exe too.
  if (!paths.portable && !paths.launcher_data && fs::exists(exe_dir / "eatlead.toml", ec)) {
    paths.portable = true;
    paths.config_root = exe_dir;
    paths.local_root = exe_dir;
  }
  if (paths.config_root.empty() || paths.local_root.empty()) {
    paths.config_root = paths.local_root = exe_dir;
  }
  return paths;
}

namespace {

/** Saves the settings the launcher changed at the runtime layer. */
void SaveSettings() {
  const fs::path file = REX_PATHS().config_file.Get();
  if (file.empty()) return;
  if (auto saved = REX_SETTINGS().Save(file); !saved) {
    REXLOG_WARN("launcher: couldn't save {}: {}", PathToUtf8(file), saved.error().GetDescription());
  }
}

/** Clears a one-shot setting such as installer.run_wizard once it has been acted on. */
void ClearOneShot(std::string_view name) {
  if (auto reset = REX_SETTINGS().Reset(name); !reset) {
    REXLOG_WARN("launcher: couldn't reset {}", name);
  }
}

#ifdef _WIN32
/**
 * The Windows picker, on a thread of its own (COM needs a single-threaded apartment). SDL's picker
 * never appeared when the wizard asked for it and left the wizard waiting forever, so this one is
 * ours and logs each step. Returns an empty path when cancelled.
 */
fs::path ShowWindowsPicker(PickRequest request, const fs::path& start) {
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {
    REXLOG_WARN("launcher: picker: COM didn't start");
    return {};
  }
  fs::path result;
  IFileOpenDialog* dialog = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
  if (FAILED(hr)) {
    REXLOG_WARN("launcher: picker: no file dialog ({:#x})", static_cast<uint32_t>(hr));
  } else {
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    options |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST;
    if (request == PickRequest::kImage) {
      static const COMDLG_FILTERSPEC kFilters[] = {{L"Xbox 360 disc image (*.iso)", L"*.iso"},
                                                   {L"All files", L"*.*"}};
      dialog->SetFileTypes(2, kFilters);
      dialog->SetTitle(L"Choose your Eat Lead disc image");
      options |= FOS_FILEMUSTEXIST;
    } else {
      options |= FOS_PICKFOLDERS;
      dialog->SetTitle(request == PickRequest::kFolder ? L"Choose the folder that contains default.xex"
                                                       : L"Choose where to install the game");
    }
    dialog->SetOptions(options);
    if (!start.empty()) {
      IShellItem* folder = nullptr;
      if (SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
        dialog->SetFolder(folder);
        folder->Release();
      }
    }
    REXLOG_INFO("launcher: picker: showing");
    // No owner window: owned by the game's window (whose thread is the SDK's), Show never returned
    // and no dialog appeared.
    hr = dialog->Show(nullptr);
    if (SUCCEEDED(hr)) {
      IShellItem* item = nullptr;
      PWSTR path = nullptr;
      if (SUCCEEDED(dialog->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        result = fs::path(path);
        CoTaskMemFree(path);
      }
      if (item) item->Release();
      REXLOG_INFO("launcher: picker: chosen");
    } else {
      REXLOG_INFO("launcher: picker: closed ({:#x})", static_cast<uint32_t>(hr));
    }
    dialog->Release();
  }
  CoUninitialize();
  return result;
}

struct PickerThread {
  std::promise<fs::path> result;
  std::atomic<DWORD> thread_id{0};
};

/** The picker's dialog window: the visible top-level window its thread made. */
HWND PickerWindow(const PickerThread& picker) {
  const DWORD thread = picker.thread_id.load();
  if (thread == 0) return nullptr;
  HWND found = nullptr;
  EnumThreadWindows(
      thread,
      [](HWND window, LPARAM out) -> BOOL {
        if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER) != nullptr) return TRUE;
        *reinterpret_cast<HWND*>(out) = window;
        return FALSE;
      },
      reinterpret_cast<LPARAM>(&found));
  return found;
}

/** Cancels the picker, as its own close button would. */
void ClosePicker(const PickerThread& picker) {
  if (HWND window = PickerWindow(picker)) PostMessageW(window, WM_CLOSE, 0, 0);
}

/**
 * Notes when Windows says a disc went in or came out, so the wizard can look at the drives again
 * then rather than polling them. Windows sends WM_DEVICECHANGE to every top-level window; this
 * subclasses the game's window to see it.
 */
class MediaWatch {
 public:
  explicit MediaWatch(rex::ui::IUISystem& ui) : ui_(ui) {
    if (ui_.IsHeadless()) return;
    auto native = ui_.GetNativeWindow();
    if (!native || native->type != rex::NativeWindow::Type::kWin32) return;
    window_ = static_cast<HWND>(native->window);
    (void)ui_.RunSynchronous([this] {
      if (!SetWindowSubclass(window_, Proc, kId, reinterpret_cast<DWORD_PTR>(this))) window_ = nullptr;
    });
  }
  ~MediaWatch() {
    if (window_) (void)ui_.RunSynchronous([this] { RemoveWindowSubclass(window_, Proc, kId); });
  }
  MediaWatch(const MediaWatch&) = delete;
  MediaWatch& operator=(const MediaWatch&) = delete;

  bool TakeChanged() { return changed_.exchange(false); }

 private:
  static constexpr UINT_PTR kId = 0x4541544C;  // 'EATL'

  static LRESULT CALLBACK Proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR,
                               DWORD_PTR self) {
    if (message == WM_DEVICECHANGE && (wparam == DBT_DEVICEARRIVAL || wparam == DBT_DEVICEREMOVECOMPLETE) &&
        lparam && reinterpret_cast<const DEV_BROADCAST_HDR*>(lparam)->dbch_devicetype == DBT_DEVTYP_VOLUME) {
      reinterpret_cast<MediaWatch*>(self)->changed_ = true;
    }
    return DefSubclassProc(window, message, wparam, lparam);
  }

  rex::ui::IUISystem& ui_;
  HWND window_ = nullptr;
  std::atomic<bool> changed_{false};
};

/** Brings the picker back in front of the game window. */
void BringPickerForward(const PickerThread& picker) {
  if (HWND window = PickerWindow(picker)) {
    ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
  }
}
#endif

#ifndef _WIN32
/** Shows SDL's native picker. Returns an empty path when cancelled. */
fs::path ShowPicker(rex::ui::IUISystem& ui, PickRequest request, const fs::path& start) {
  rex::ui::FileDialogConfig config;
  config.default_location = start;
  switch (request) {
    case PickRequest::kImage:
      config.mode = rex::ui::FileDialogConfig::Mode::kOpenFile;
      config.title = "Choose your Eat Lead disc image";
      config.filters = {{"Xbox 360 disc image", "iso"}, {"All files", "*"}};
      break;
    case PickRequest::kFolder:
      config.mode = rex::ui::FileDialogConfig::Mode::kOpenFolder;
      config.title = "Choose the folder that contains default.xex";
      break;
    case PickRequest::kTarget:
      config.mode = rex::ui::FileDialogConfig::Mode::kOpenFolder;
      config.title = "Choose where to install the game";
      break;
    default:
      return {};
  }
  auto chosen = ui.ShowFileDialog(config);
  if (!chosen) {
    REXLOG_WARN("launcher: the file dialog failed: {}", chosen.error().GetDescription());
    return {};
  }
  return chosen->empty() ? fs::path() : chosen->front();
}
#endif

/** What preparing the shader cache for this install reads and where it writes. */
ShaderPrepPlan ShaderPlanFor(const ShaderCachePaths& paths, ShaderBackend backend, const InstallRecord& record) {
  ShaderPrepPlan plan;
  plan.paths = paths;
  plan.kind = record.kind;
  plan.game_path = record.game_path;
  plan.game_manifest = record.manifest_id;
  plan.backend = backend;
  return plan;
}

/**
 * The backend whose storage the SDK will read: the graphics driver it selected in app.Init() (a
 * Windows player can run Vulkan), not the platform's usual one (review R3). Nothing to prepare
 * with no Xenos driver, or with shader storage off.
 */
std::optional<ShaderBackend> ShaderBackendInUse(rex::app::TitleApp& app) {
  rex::gpu::IGraphicsSystem& gpu = app.GetGraphics();
  if (!gpu.HasDriver()) return std::nullopt;
  if (auto store = REX_SETTINGS().Find("gpu.xenos.store_shaders"); store && (*store)->GetText() == "false") {
    return std::nullopt;
  }
  return ShaderBackendFromDriver(gpu.GetDriverName());
}

void LogShaderReport(const ShaderPrepReport& report) {
  for (const std::string& line : report.log) REXLOG_INFO("launcher: {}", line);
  if (report.state == PrepState::kFailed) REXLOG_WARN("launcher: shaders: preparing failed: {}", report.error);
  REXLOG_INFO("launcher: shaders: {} ({} rebuilt, {} dropped, {} lists merged, {} refused, {} pipelines added)",
              report.state == PrepState::kDone ? "prepared" : report.state == PrepState::kCancelled ? "skipped" : "not prepared",
              report.shaders_rebuilt, report.shaders_dropped, report.lists_merged, report.lists_refused,
              report.records_added);
}

/**
 * Prepares the shader cache before the title when shaders.state says it was prepared from something
 * else (an update, usually). Returns false when the player closed the window meanwhile.
 */
bool PrepareShadersAtStart(rex::app::TitleApp& app, LauncherWindow& window, const ShaderPrepPlan& plan) {
  if (!NeedsPreparation(plan)) return true;
  REXLOG_INFO("launcher: shaders: the cache was prepared for another version; preparing it");
  ShaderPrepJob job(plan);
  job.Start();
  ShaderPrepDialog dialog(job);
  rex::ui::IUISystem& ui = app.GetUI();
  rex::ScopeGuard listening = ui.AddEventListener(dialog);
  std::optional<rex::ScopeGuard> shown;
  const auto started = std::chrono::steady_clock::now();
  bool closed = false;
  while (!job.Finished()) {
    if (!app.RunFrame() || dialog.TakeQuit()) {
      closed = true;
      break;
    }
    // Usually done before anyone would notice; the dialog shows only if it isn't.
    if (!shown && std::chrono::steady_clock::now() - started >= std::chrono::seconds(1)) {
      window.Show();
      shown.emplace(ui.AddDialog(dialog));
    }
    if (dialog.TakeSkip()) break;
  }
  if (job.Finished()) {
    LogShaderReport(job.Report());
  } else {
    job.Cancel();  // Skip or close: the job stops on its own and stamps nothing.
    REXLOG_INFO("launcher: shaders: skipped; preparing again next start");
  }
  dialog.Close();
  for (int frame = 0; shown && !closed && !dialog.Gone() && frame < 100 && app.RunFrame(); ++frame) {
  }
  shown.reset();
  return !closed;
}

/** Runs the wizard until the player presses Play or closes it. Returns the record to launch. */
std::optional<InstallRecord> RunWizard(rex::app::TitleApp& app, LauncherWindow& window, const LauncherPaths& paths,
                                       std::optional<InstallRecord> existing,
                                       const HealthReport& health, bool verify,
                                       WizardModel::ShaderPlanner shader_planner, bool* shaders_attempted) {
  WizardModel model(BuiltinManifest(), paths, existing, health);
  model.SetShaderPlanner(std::move(shader_planner));
  if (verify && existing) {
    model.BeginVerify(*existing);
  } else {
    // First install: say up front if this PC needs something, and look for the game file.
    if (!existing) {
      const SystemInfo system = CollectSystemInfo();
      for (const GpuInfo& gpu : system.gpus) {
        REXLOG_INFO("launcher: graphics {} (driver {}, DirectX 12 {})", gpu.name, gpu.DriverText(),
                    gpu.d3d12 ? "yes" : "no");
      }
      std::vector<PreflightIssue> issues = Preflight(system);
      REXLOG_INFO("launcher: {} ({}), preflight found {} issue(s)", system.os, system.cpu, issues.size());
      for (const PreflightIssue& issue : issues) REXLOG_WARN("launcher: preflight: {}", issue.headline);
      model.SetPreflight(std::move(issues));
    }
    if (health.health == InstallHealth::kNotInstalled) {
      model.StartSearch(DefaultSearchFolders());
      // A player who put the Xbox 360 disc in the PC's drive is told why that can't work.
      model.CheckDiscDrives();
    }
  }
  WizardDialog dialog(model);
  rex::ui::IUISystem& ui = app.GetUI();
  rex::ScopeGuard listening = ui.AddEventListener(dialog);
  window.Show();  // Somewhere to drop the game file onto, even when the game plays fullscreen.
  rex::ScopeGuard shown = ui.AddDialog(dialog);
#ifdef _WIN32
  MediaWatch media(ui);
#endif
  fs::path last_folder = existing ? existing->source.parent_path() : fs::path();
  while (app.RunFrame()) {
    if (dialog.Quit()) break;
    {
      auto lock = dialog.Lock();
      if (model.Finished()) break;
#ifdef _WIN32
      // Left set on other pages, so a disc that came or went meanwhile is looked at on Welcome.
      if (model.Page() == WizardPage::kWelcome && media.TakeChanged()) model.CheckDiscDrives();
#endif
    }
    const PickRequest request = dialog.TakePickRequest();
    if (request == PickRequest::kOpenGuide || request == PickRequest::kOpenLink) {
      const std::string url = request == PickRequest::kOpenGuide ? WizardDialog::kDumpingGuide : dialog.TakeLink();
      if (!OpenUrl(url)) REXLOG_WARN("launcher: couldn't open {}", url);
    } else if (request == PickRequest::kReport) {
      dialog.SetReportResult(WriteProblemReportForPlayer(paths, health.detail));
    } else if (request != PickRequest::kNone) {
      dialog.BeginPick(request);
#ifdef _WIN32
      // The picker runs on its own thread while the wizard keeps drawing (pages disabled, under a
      // notice that can bring the picker forward or stop waiting for it; Quit stays live).
      auto picker = std::make_shared<PickerThread>();
      std::future<fs::path> picked = picker->result.get_future();
      std::thread([picker, request, start = last_folder] {
        picker->thread_id = GetCurrentThreadId();
        picker->result.set_value(ShowWindowsPicker(request, start));
      }).detach();
      bool leave = false;
      bool abandoned = false;
      while (picked.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
        if (!app.RunFrame()) {
          ClosePicker(*picker);
          leave = true;
          break;
        }
        (void)dialog.TakePickRequest();
        bool stop = dialog.Quit();
        {
          auto lock = dialog.Lock();
          stop = stop || model.Finished();
        }
        if (stop) {
          // Quit doesn't wait for the picker: close it and go.
          ClosePicker(*picker);
          leave = true;
          break;
        }
        // "Close it" (or a typed path) ends the wait even when the picker never showed a window;
        // the thread is left to finish on its own and anything it returns is dropped.
        if (!dialog.ObservePicker(PickerWindow(*picker) != nullptr)) {
          if (dialog.TakeClosePicker()) ClosePicker(*picker);
          abandoned = true;
          break;
        }
        if (dialog.TakeShowPicker()) BringPickerForward(*picker);
      }
      if (leave) break;
      if (abandoned) {
        REXLOG_INFO("launcher: picker: stopped waiting for it");
        dialog.SuppressLatchedClicks();
        continue;
      }
      const fs::path chosen = picked.get();
#else
      const fs::path chosen = ShowPicker(ui, request, last_folder);
#endif
      dialog.SuppressLatchedClicks();
      if (!chosen.empty()) last_folder = chosen.parent_path();
      dialog.ApplyPick(request, chosen);
    }
  }
  auto lock = dialog.Lock();
  *shaders_attempted = model.ShaderPrepAttempted();
  if (model.ShaderPrepAttempted()) LogShaderReport(model.ShaderPrepResult());
  if (!model.Finished()) return std::nullopt;
  if (!paths.recomp_launcher && GetUpdaterSettings().check_on_startup.Get() != model.CheckForUpdates()) {
    (void)GetUpdaterSettings().check_on_startup.Set(rex::SettingLayer::kRuntime,
                                                    model.CheckForUpdates());
  }
  return model.Record();
}


/**
 * Shows the save picker until the player plays a slot or quits. The controller is read here: the
 * dialog takes no exclusive input, which would hide the pads. Returns the slot, or nothing.
 */
std::optional<int> RunSlotPicker(rex::app::TitleApp& app, SlotPicker& picker, bool first) {
  SlotPickerDialog dialog(picker, LauncherLanguage());
  rex::ui::IUISystem& ui = app.GetUI();
  rex::ScopeGuard listening = ui.AddEventListener(dialog);
  // In the player's own window mode: it is a pad-friendly full-window screen, nothing to drop files on.
  rex::ScopeGuard shown = ui.AddDialog(dialog);
  rex::hid::IInputSystem& input = app.GetInput();
  for (uint32_t user = 0; user < rex::hid::IInputSystem::kMaxUsers; ++user) (void)input.TakePadPresses(user);
  PickerPad pad;
  eatlead::cursor::PadUse pad_use;  // the pointer: a new press or a stick moved, not one held
  const auto started = std::chrono::steady_clock::now();
  auto refreshed = started;
  if (const std::string debug = GetSaveSlotSettings().debug_pick.Get(); !first && !debug.empty()) {
    // A scripted run never waits for a player: the slot it picked was taken, so it stops.
    REXLOG_WARN("launcher: slots: debug pick {} was taken meanwhile", debug);
    return std::nullopt;
  } else if (!debug.empty()) {
    auto lock = dialog.Lock();
    if (debug == "new") {
      picker.NewSlot();
    } else if (const auto slot = ParseSlotNumber(debug)) {
      for (size_t i = 0; i < picker.Slots().size(); ++i) {
        if (picker.Slots()[i].number == *slot) picker.SetCursor(i);
      }
    }
    picker.Play();
    if (!picker.Chosen()) {
      REXLOG_WARN("launcher: slots: debug pick {} refused ({})", debug, static_cast<int>(picker.Message()));
      picker.Handle(PickerInput::kQuit);
    }
  }
  while (true) {
    {
      auto lock = dialog.Lock();
      for (const std::string& line : picker.TakeLog()) REXLOG_INFO("launcher: slots: {}", line);
      if (picker.Chosen() || picker.QuitRequested()) break;
    }
    if (!app.RunFrame()) return std::nullopt;
    // Every couple of seconds: a copy of the game that closed meanwhile frees its slot's buttons.
    if (std::chrono::steady_clock::now() - refreshed >= std::chrono::seconds(2)) {
      refreshed = std::chrono::steady_clock::now();
      auto lock = dialog.Lock();
      if (picker.Screen() == PickerScreen::kList) picker.Refresh();
    }
    uint16_t presses = 0;
    uint16_t held = 0;
    int16_t lx = 0;
    int16_t ly = 0;
    for (uint32_t user = 0; user < rex::hid::IInputSystem::kMaxUsers; ++user) {
      if (auto taken = input.TakePadPresses(user)) presses |= *taken;
      if (auto state = input.GetState(user)) {
        held |= state->state.buttons;
        if (std::abs(state->state.thumb_lx) > std::abs(lx)) lx = state->state.thumb_lx;
        if (std::abs(state->state.thumb_ly) > std::abs(ly)) ly = state->state.thumb_ly;
      }
    }
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    const std::vector<PickerInput> inputs = pad.Update(dialog.Screen(), presses, held, lx, ly, now);
    if (pad_use.Update(held, 0, 0, lx, ly, 0, 0) || presses) eatlead::cursor::NotePad();
    if (!inputs.empty()) dialog.PadInput(inputs);
  }
  auto lock = dialog.Lock();
  return picker.Chosen();
}

/**
 * Shows "Your save looks damaged" until the player dismisses it, which is then remembered for that
 * copy. Returns false when the window was closed instead (not dismissed: it shows again next time).
 */
bool RunDamageNotice(rex::app::TitleApp& app, const fs::path& slot_root, const fs::path& copy) {
  REXLOG_WARN("launcher: slots: damaged-save notice shown, the copy is in {}", PathToUtf8(copy));
  const auto dismiss = [&] {
    if (auto seen = DismissDamageNotice(slot_root); !seen) {
      REXLOG_WARN("launcher: slots: couldn't remember the notice was seen: {}", seen.error());
    }
    REXLOG_INFO("launcher: slots: damaged-save notice dismissed");
    return true;
  };
  if (const std::string debug = GetSaveSlotSettings().debug_notice.Get(); debug == "ok") {
    return dismiss();
  } else if (debug == "close") {
    REXLOG_INFO("launcher: slots: damaged-save notice closed without dismissing (debug)");
    return false;
  }
  DamageNoticeDialog dialog(copy, slot_root, LauncherLanguage());
  rex::ui::IUISystem& ui = app.GetUI();
  rex::ScopeGuard listening = ui.AddEventListener(dialog);
  rex::ScopeGuard shown = ui.AddDialog(dialog);
  rex::hid::IInputSystem& input = app.GetInput();
  for (uint32_t user = 0; user < rex::hid::IInputSystem::kMaxUsers; ++user) (void)input.TakePadPresses(user);
  while (!dialog.Dismissed()) {
    if (!app.RunFrame()) {
      REXLOG_INFO("launcher: slots: damaged-save notice closed without dismissing");
      return false;
    }
    uint16_t presses = 0;
    for (uint32_t user = 0; user < rex::hid::IInputSystem::kMaxUsers; ++user) {
      if (auto taken = input.TakePadPresses(user)) presses |= *taken;
    }
    if (presses) {
      eatlead::cursor::NotePad();
      dialog.PadInput(presses);
    }
    if (dialog.TakeOpenRequest() && !OpenFolder(copy)) {
      REXLOG_WARN("launcher: slots: couldn't open {}", PathToUtf8(copy));
      dialog.SetOpenFailed();
    }
  }
  return dismiss();
}

/**
 * Settles which save slot this run plays, before the title starts: takes the slot's lock, shows the
 * picker when it should, restarts into another slot when one is picked, and backs up the save.
 * Returns false when this copy should shut down (the player quit, or it restarted into another slot).
 * With app.user_root on the command line (the dev setups), none of this runs.
 */
bool SettleSaveSlot(rex::app::TitleApp& app, const rex::CLIArgList& args, SlotLock& lock) {
  auto& user_root = REX_PATHS().user_root;
  if (user_root.GetLayer() > rex::SettingLayer::kTitle) {
    REXLOG_INFO("launcher: slots: the user folder is set outside the launcher ({}); no save slots",
                PathToUtf8(user_root.Get()));
    return true;
  }
  const SlotLayout layout{CurrentPaths().config_root};
  const SlotStart start = g_slot_start;
  if (user_root.Get().lexically_normal().make_preferred() != layout.Root(start.slot).lexically_normal().make_preferred()) {
    // Never pick or lock a slot that isn't the folder the game will use.
    REXLOG_WARN("launcher: slots: the user folder is {}, not slot {}'s; no save slots", PathToUtf8(user_root.Get()),
                start.slot);
    return true;
  }
  std::string warning;
  SlotMetadata metadata = SlotMetadata::Load(layout.MetadataFile(), &warning);
  if (!warning.empty()) REXLOG_WARN("launcher: slots: {}; using default names", warning);
  SaveSlotSettings& settings = GetSaveSlotSettings();
  const bool asked = settings.choose_on_next_start.Get();
  if (asked) {
    ClearOneShot("save_slots.choose_on_next_start");
    SaveSettings();
  }
  // After a restart the old copy may still be closing: give it a moment to let go.
  const bool locked = lock.TryLock(layout, start.slot, start.from_restart ? std::chrono::seconds(10)
                                                                          : std::chrono::milliseconds(0));
  const size_t count = ListSlots(layout).size();
  REXLOG_INFO("launcher: slots: slot {} of {}{}{}{}", start.slot, count, start.from_restart ? ", kept from a restart" : "",
              asked ? ", the player asked to choose" : "", locked ? "" : ", in use by another copy");
  int slot = start.slot;
  if (ShouldShowPicker(count, asked, start.from_restart, !locked)) {
    lock.Unlock();
    SlotPicker picker(layout, start.slot, metadata, MoveToTrash);
    for (bool first = true;; first = false) {
      const std::optional<int> chosen = RunSlotPicker(app, picker, first);
      metadata = picker.Metadata();
      if (!chosen) {
        REXLOG_INFO("launcher: slots: closed without choosing");
        return false;
      }
      slot = *chosen;
      if (slot != start.slot) {
        // The SDK has already fixed this copy's user folder: the next copy starts in the slot.
        metadata.last = slot;
        if (auto saved = metadata.Save(layout.MetadataFile()); !saved) {
          REXLOG_WARN("launcher: slots: {}", saved.error());
        }
        SetSlotEnvironment(slot);
        REXLOG_INFO("launcher: slots: restarting into slot {}", slot);
        if (!RestartWithSameArgs(args)) REXLOG_ERROR("launcher: slots: couldn't restart into slot {}", slot);
        return false;
      }
      // A short wait: another copy's picker checking which slots are in use holds each lock briefly.
      if (lock.TryLock(layout, slot, std::chrono::seconds(1))) break;
      // Back to the picker, which says the slot is in use, so the player sees why rather than the
      // program just closing.
      picker.Taken();
    }
  }
  // Inherited by the program's own restarts (an update, PC Settings), which keep this slot.
  SetSlotEnvironment(slot);
  if (metadata.last != slot) {
    metadata.last = slot;
    if (auto saved = metadata.Save(layout.MetadataFile()); !saved) REXLOG_WARN("launcher: slots: {}", saved.error());
  }
  const BackupResult backup = RotateSaveBackups(layout.Root(slot));
  constexpr const char* kOutcomes[] = {"no save to back up", "backup 1 is already this save", "save backed up",
                                       "save NOT backed up, it looks damaged", "backup failed"};
  REXLOG_INFO("launcher: slots: playing slot {} in {}: {}{}", slot, PathToUtf8(layout.Root(slot)),
              kOutcomes[static_cast<int>(backup.outcome)], backup.detail.empty() ? "" : " (" + backup.detail + ")");
  if (backup.outcome == BackupOutcome::kDamaged) {
    // Once the damaged save is played over, the rotation would push the last good one out in a few
    // starts: keep a copy of it where the rotation never goes.
    const KeepResult kept = KeepCopyBeforeDamage(layout.Root(slot));
    constexpr const char* kKept[] = {"kept a copy of the last good save in", "the last good save is already kept in",
                                     "no backup is a good save, nothing to keep", "couldn't keep a copy of the last good save"};
    REXLOG_INFO("launcher: slots: {}{}{}", kKept[static_cast<int>(kept.outcome)],
                kept.folder.empty() ? "" : " " + PathToUtf8(kept.folder), kept.detail.empty() ? "" : ": " + kept.detail);
  }
  // Until the player has seen it, even if the save is fine again by now. Never for a copy already seen.
  if (const auto copy = DamageNoticeDue(layout.Root(slot)); copy && !RunDamageNotice(app, layout.Root(slot), *copy)) {
    return false;
  }
  return true;
}
}  // namespace

int ConfiguredSaveSlot() {
  if (REX_PATHS().user_root.GetLayer() > rex::SettingLayer::kTitle) return 0;
  return g_slot_start.slot;
}

bool PreviousVersionKept() { return PreviousVersionKept(CurrentPaths()); }

bool StartedByRecompLauncher() { return CurrentPaths().recomp_launcher; }

namespace {
ReportContext MakeReportContext(const LauncherPaths& paths, const std::string& note) {
  ReportContext context;
  context.paths = paths;
  context.version = EATLEAD_VERSION;
  std::optional<InstallRecord> record;
  if (auto loaded = InstallRecord::Load(paths.InstallRecord())) record = std::move(*loaded);
  const HealthReport health = CheckInstall(record, BuiltinManifest());
  context.install_summary =
      std::format("{}, health {}{}{}", record ? std::string(InstallKindName(record->kind)) : "not installed",
                  static_cast<int>(health.health), health.detail.empty() ? "" : " (" + health.detail + ")",
                  note.empty() || note == health.detail ? "" : "; " + note);
  return context;
}
}  // namespace

std::string WriteProblemReportForPlayer(const LauncherPaths& paths, const std::string& note) {
  const ReportContext context = MakeReportContext(paths, note);
  const fs::path desktop = ReportFolder();
  rex::log::Flush();  // this run's log, up to now
  auto written = WriteProblemReportToFirst(context, CollectSystemInfo(), {desktop, ReportFallbackFolder(context)});
  if (!written) {
    REXLOG_ERROR("launcher: problem report failed: {}", written.error());
    return "Sorry, the report couldn't be saved: " + written.error();
  }
  REXLOG_INFO("launcher: wrote a problem report");
  const std::string where = written->parent_path() == desktop ? std::string("on your Desktop")
                                                              : "in " + PathToUtf8(written->parent_path());
  return std::format("Saved \"{}\" {}. Please attach that file when you tell us what "
                     "happened. It contains logs and settings, not your name or personal files.",
                     PathToUtf8(written->filename()), where);
}

GameReport WriteProblemReportFromGame(const std::string& description, const fs::path& preferred_folder,
                                      const fs::path& log_folder) {
  GameReport report;
  ReportContext context = MakeReportContext(CurrentPaths(), {});
  context.description = description;
  context.log_folder = log_folder;
  const fs::path desktop = preferred_folder.empty() ? ReportFolder() : preferred_folder;
  report.log_folder = context.LogFolder();
  // The typed text stays out of the log: only its length.
  REXLOG_INFO("launcher: problem report from the game: writing ({} bytes typed)", description.size());
  // This run's log is one of the newest: everything logged so far goes in.
  rex::log::Flush();
  auto written = WriteProblemReportToFirst(context, CollectSystemInfo(), {desktop, ReportFallbackFolder(context)});
  if (!written) {
    REXLOG_ERROR("launcher: problem report failed: {}", written.error());
    report.error = written.error();
    return report;
  }
  report.saved = true;
  report.zip = *written;
  report.folder = written->parent_path();
  report.fallback = report.folder != desktop;
  REXLOG_INFO("launcher: wrote a problem report{}", report.fallback ? " in the fallback folder" : "");
  return report;
}

rex::Result<void> Configure(rex::app::TitleApp& app, rex::SettingsRegistry& settings) {
  REX_TRY_VOID(settings.Register(GetInstallerSettings()));
  REX_TRY_VOID(settings.Register(GetUpdaterSettings()));
  REX_TRY_VOID(settings.Register(GetPrecompileDebugSettings()));
  REX_TRY_VOID(settings.Register(GetSaveSlotSettings()));
#ifdef _WIN32
  REX_TRY_VOID(settings.Register(GetDiscIconSettings()));
#endif
  const LauncherPaths paths = CurrentPaths();
  // Main has already refused to start; set nothing that would write anywhere.
  if (!paths.data_error.empty()) return {};
  // No install yet: the wizard comes first, so open straight into an ordinary window.
  if (std::error_code ec; !fs::exists(paths.InstallRecord(), ec)) LauncherWindow::OpenWindowed(app.GetUI());
  // The save slot, now: app.user_root is frozen once the SDK's modules start. The one a restart of
  // this program names, else the last one played; Main may still show the picker.
  const SlotLayout slots{paths.config_root};
  g_slot_start = ChooseStartSlot(slots, SlotEnvironment(), SlotMetadata::Load(slots.MetadataFile()));
  if (paths.portable) {
    // Slot 1 is the SDK's own default here, left exactly as it was. The portable cache defaults to
    // inside the user folder: the other slots keep using slot 1's.
    if (g_slot_start.slot != 1) {
      REX_TRY_VOID(REX_PATHS().user_root.Set(rex::SettingLayer::kTitle, slots.Root(g_slot_start.slot)));
      REX_TRY_VOID(REX_PATHS().cache_root.Set(rex::SettingLayer::kTitle, slots.Root(1) / "cache"));
    }
    return {};
  }
  // Saves and settings roam in %APPDATA%; caches and logs stay in %LOCALAPPDATA%. The SDK default
  // is the exe folder whenever it's writable, which a per-user install always is. Under Recomp
  // Launcher with a data folder, both roots are that folder, so everything goes there.
  REX_TRY_VOID(app.root.Set(rex::SettingLayer::kTitle, paths.config_root));
  REX_TRY_VOID(app.log_root.Set(rex::SettingLayer::kTitle, paths.LogRoot()));
  REX_TRY_VOID(REX_PATHS().user_root.Set(rex::SettingLayer::kTitle, slots.Root(g_slot_start.slot)));
  REX_TRY_VOID(REX_PATHS().cache_root.Set(rex::SettingLayer::kTitle, paths.CacheRoot()));
  return {};
}

int Main(rex::app::TitleApp& app, const rex::CLIArgList& args) {
  // A data folder from Recomp Launcher that can't be used: falling back to the usual folders would
  // put this run's saves where the player's others aren't (and outside the launcher's backups), so
  // nothing starts and nothing is written.
  if (const LauncherPaths paths = CurrentPaths(); !paths.data_error.empty()) {
    const auto headless = args.Get("kernel.headless");
    ShowDataFolderRefusal(paths.data_error, headless && *headless != "false");
    return kExitDataFolderRefused;
  }
  // The uninstaller runs "eatlead.exe --delete-game-files" before it removes the program: delete
  // only what the install wizard copied, without opening a window.
  if (args.Has("delete-game-files")) {
    // The exit code tells the uninstaller what happened, so it can tell the player (setup.iss).
    const DeleteResult result = DeleteInstalledGame(CurrentPaths(), BuiltinManifest());
    std::fprintf(stderr, "eatlead: %s\n", result.log.c_str());
    return result.ExitCode();
  }
  if (!app.Init(args)) return app.Shutdown();
  if (const LauncherPaths paths = CurrentPaths(); paths.recomp_launcher || !paths.data_note.empty()) {
    REXLOG_INFO("launcher: started by Recomp Launcher: {}; {}", paths.recomp_launcher ? "yes, updates are its job" : "no",
                paths.data_note.empty() ? "no data folder given" : paths.data_note);
  }

  auto& game_root = app.GetTitleRuntime().GetTitlePaths().game_root;
  const bool dev_mode = game_root.GetLayer() > rex::SettingLayer::kTitle && !game_root.Get().empty();
  std::jthread health_timer;
  // Held until the process ends: the SDK appends to the shader storage all through play, so another
  // copy of the game mustn't prepare (rename over) those files meanwhile. The OS drops it on a crash.
  ShaderCacheLock shader_lock;
  // The same for the save slot being played: a second copy can't play it at the same time.
  SlotLock slot_lock;
  std::optional<PrecompileRuntime> precompile;
  // The update prompt, wizard and shader preparation show in an ordinary window; the title gets
  // the window back in the player's own mode.
  LauncherWindow window(app.GetUI());
  if (!dev_mode) {
    const LauncherPaths paths = CurrentPaths();
    if (RunStartupUpdates(app, window, paths, args)) return app.Shutdown();  // Restarted into another version.
    // The SDK's own cache root: portable mode leaves it at the SDK default.
    const ShaderCachePaths shader_paths = ShaderCachePathsFor(paths.exe_dir, REX_PATHS().cache_root.Get());
    if (!shader_lock.TryLock(shader_paths.Lock())) {
      REXLOG_WARN("launcher: shaders: another copy of the game is using the shader cache; not preparing it");
    }
    const std::optional<ShaderBackend> shader_backend = ShaderBackendInUse(app);
    if (!shader_backend) REXLOG_INFO("launcher: shaders: no shader storage with this driver; nothing to prepare");
    const auto shader_planner = [&](const InstallRecord& installed) -> std::optional<ShaderPrepPlan> {
      if (!shader_lock.Held() || !shader_backend) return std::nullopt;
      return ShaderPlanFor(shader_paths, *shader_backend, installed);
    };
    bool shaders_attempted = false;
    std::optional<InstallRecord> record;
    if (auto loaded = InstallRecord::Load(paths.InstallRecord())) {
      record = std::move(*loaded);
    } else if (fs::exists(paths.InstallRecord())) {
      REXLOG_WARN("launcher: {}", loaded.error());
    }
    const HealthReport health = CheckInstall(record, BuiltinManifest());
    InstallerSettings& installer = GetInstallerSettings();
    const bool verify = installer.verify_on_next_start.Get() && health.health == InstallHealth::kOk;
    const bool wizard =
        installer.run_wizard.Get() || verify || health.health != InstallHealth::kOk;
    REXLOG_INFO("launcher: version {}, install health {}{}", EATLEAD_VERSION,
                static_cast<int>(health.health), health.detail.empty() ? "" : ", " + health.detail);
    if (wizard) {
      if (installer.run_wizard.Get()) ClearOneShot("installer.run_wizard");
      if (installer.verify_on_next_start.Get()) ClearOneShot("installer.verify_on_next_start");
      record = RunWizard(app, window, paths, record, health, verify, shader_planner, &shaders_attempted);
      SaveSettings();
      if (!record) return app.Shutdown();  // Closed without installing.
    }
    if (auto set = game_root.Set(rex::SettingLayer::kTitle, record->game_path); !set) {
      REXLOG_ERROR("launcher: can't use {}: {}", PathToUtf8(record->game_path),
                   set.error().GetDescription());
      return app.Shutdown();
    }
    // After an update (or a skipped page last time). Not again straight after the wizard's page.
    if (!shaders_attempted) {
      if (const auto plan = shader_planner(*record); plan && !PrepareShadersAtStart(app, window, *plan)) {
        return app.Shutdown();
      }
    }
  }
  // After the wizard and any update restart, before the title: the slot the game will use.
  if (!SettleSaveSlot(app, args, slot_lock)) return app.Shutdown();
  window.Restore();
  if (app.LaunchTitle()) {
    // The title is held while its stored pipelines are created (gpu.xenos.precompile_hold_title):
    // the "Optimising shaders" screen, in dev mode too.
    precompile.emplace(app);
    if (!dev_mode) {
      const LauncherPaths paths = CurrentPaths();
      StartBackgroundCheck(paths);
      health_timer = StartHealthTimer(paths);
    }
    app.Run();
  }
  health_timer = {};  // Stops it: quitting within the first minute doesn't count as healthy.
  if (precompile) precompile->RequestStop();
  const int code = app.Shutdown();
  precompile.reset();
  return code;
}

}  // namespace eatlead::launcher
