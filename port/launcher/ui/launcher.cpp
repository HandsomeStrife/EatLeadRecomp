// eatlead launcher - startup flow

#include "launcher.h"

#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/platform/file.h>
#include <rex/kernel/title_paths.h>
#include <rex/kernel/title_runtime.h>
#include <rex/ui/ui_system.h>

#include "core/install_state.h"
#include "core/open_url.h"
#include "core/paths.h"
#include "core/wizard_model.h"
#include "launcher_settings.h"
#include "update_flow.h"
#include "wizard_dialog.h"

namespace eatlead::launcher {

namespace {

/** Dev setups keep everything next to the exe: portable.txt, or an eatlead.toml already there. */
LauncherPaths CurrentPaths() {
  const fs::path exe_dir = rex::platform::GetExecutableFolder();
  LauncherPaths paths = ResolvePaths(exe_dir);
  std::error_code ec;
  if (!paths.portable && fs::exists(exe_dir / "eatlead.toml", ec)) {
    paths.portable = true;
    paths.config_root = exe_dir;
    paths.local_root = exe_dir;
  }
  if (paths.config_root.empty() || paths.local_root.empty()) {
    paths.config_root = paths.local_root = exe_dir;
  }
  return paths;
}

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

/** Shows a native picker on the UI thread. Returns an empty path when cancelled. */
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

/** Runs the wizard until the player presses Play or closes it. Returns the record to launch. */
std::optional<InstallRecord> RunWizard(rex::app::TitleApp& app, const LauncherPaths& paths,
                                       std::optional<InstallRecord> existing,
                                       const HealthReport& health, bool verify) {
  WizardModel model(BuiltinManifest(), paths, existing, health);
  if (verify && existing) model.BeginVerify(*existing);
  WizardDialog dialog(model);
  rex::ui::IUISystem& ui = app.GetUI();
  rex::ScopeGuard listening = ui.AddEventListener(dialog);
  rex::ScopeGuard shown = ui.AddDialog(dialog);
  fs::path last_folder = existing ? existing->source.parent_path() : fs::path();
  while (app.RunFrame()) {
    if (dialog.Quit()) break;
    {
      auto lock = dialog.Lock();
      if (model.Finished()) break;
    }
    const PickRequest request = dialog.TakePickRequest();
    if (request == PickRequest::kOpenGuide) {
      if (!OpenUrl(WizardDialog::kDumpingGuide)) {
        REXLOG_WARN("launcher: couldn't open {}", WizardDialog::kDumpingGuide);
      }
    } else if (request != PickRequest::kNone) {
      const fs::path chosen = ShowPicker(ui, request, last_folder);
      if (!chosen.empty()) last_folder = chosen.parent_path();
      dialog.ApplyPick(request, chosen);
    }
  }
  auto lock = dialog.Lock();
  if (!model.Finished()) return std::nullopt;
  if (GetUpdaterSettings().check_on_startup.Get() != model.CheckForUpdates()) {
    (void)GetUpdaterSettings().check_on_startup.Set(rex::SettingLayer::kRuntime,
                                                    model.CheckForUpdates());
  }
  return model.Record();
}

}  // namespace

rex::Result<void> Configure(rex::app::TitleApp& app, rex::SettingsRegistry& settings) {
  REX_TRY_VOID(settings.Register(GetInstallerSettings()));
  REX_TRY_VOID(settings.Register(GetUpdaterSettings()));
  const LauncherPaths paths = CurrentPaths();
  if (paths.portable) return {};
  // Saves and settings roam in %APPDATA%; caches and logs stay in %LOCALAPPDATA%. The SDK default
  // is the exe folder whenever it's writable, which a per-user install always is.
  REX_TRY_VOID(app.root.Set(rex::SettingLayer::kTitle, paths.config_root));
  REX_TRY_VOID(app.log_root.Set(rex::SettingLayer::kTitle, paths.LogRoot()));
  REX_TRY_VOID(REX_PATHS().user_root.Set(rex::SettingLayer::kTitle, paths.UserRoot()));
  REX_TRY_VOID(REX_PATHS().cache_root.Set(rex::SettingLayer::kTitle, paths.CacheRoot()));
  return {};
}

int Main(rex::app::TitleApp& app, const rex::CLIArgList& args) {
  if (!app.Init(args)) return app.Shutdown();

  auto& game_root = app.GetTitleRuntime().GetTitlePaths().game_root;
  const bool dev_mode = game_root.GetLayer() > rex::SettingLayer::kTitle && !game_root.Get().empty();
  std::jthread health_timer;
  if (!dev_mode) {
    const LauncherPaths paths = CurrentPaths();
    if (RunStartupUpdates(app, paths, args)) return app.Shutdown();  // Restarted into another version.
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
      record = RunWizard(app, paths, record, health, verify);
      SaveSettings();
      if (!record) return app.Shutdown();  // Closed without installing.
    }
    if (auto set = game_root.Set(rex::SettingLayer::kTitle, record->game_path); !set) {
      REXLOG_ERROR("launcher: can't use {}: {}", PathToUtf8(record->game_path),
                   set.error().GetDescription());
      return app.Shutdown();
    }
  }
  if (app.LaunchTitle()) {
    if (!dev_mode) {
      const LauncherPaths paths = CurrentPaths();
      StartBackgroundCheck(paths);
      health_timer = StartHealthTimer(paths);
    }
    app.Run();
  }
  health_timer = {};  // Stops it: quitting within the first minute doesn't count as healthy.
  return app.Shutdown();
}

}  // namespace eatlead::launcher
