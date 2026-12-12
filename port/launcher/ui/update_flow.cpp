// eatlead launcher - updater startup flow

#include "update_flow.h"

#include <chrono>
#include <format>

#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/platform/file.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

#include "core/open_url.h"
#include "launcher_settings.h"
#include "update_dialog.h"
#include "updater/updater.h"

namespace eatlead::launcher {

namespace {

constexpr const char* kBetaFeed =
    "https://github.com/HandsomeStrife/EatLeadRecomp/releases/download/beta-channel/";
constexpr const char* kReleasesPage = "https://github.com/HandsomeStrife/EatLeadRecomp/releases/latest";
constexpr auto kHealthyAfter = std::chrono::seconds(60);

int64_t Now() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

UpdaterContext MakeContext(const LauncherPaths& paths, Transport* transport) {
  UpdaterContext context;
  context.program_dir = paths.exe_dir;
  context.key = ReleaseKey();
  context.transport = transport;
  context.current = CurrentVersion();
  context.managed_elsewhere = paths.recomp_launcher;
  return context;
}

/** Checks the configured feeds and keeps the best result. */
CheckResult CheckFeeds(const UpdaterContext& context) {
  UpdaterSettings& settings = GetUpdaterSettings();
  // Playtest builds are prereleases, and GitHub's "latest" skips prereleases: a prerelease build
  // follows the prerelease feed too, or playtesters would never be offered an update.
  const bool beta = settings.channel.Get() == "beta" || CurrentVersion().IsPrerelease();
  std::vector<std::string> feeds = {settings.feed_url.Get()};
  // A custom feed (testing) replaces both; the default stable feed is joined by the beta one.
  if (beta && settings.feed_url.GetLayer() == rex::SettingLayer::kDefault) feeds.emplace_back(kBetaFeed);
  CheckResult best;
  for (const std::string& feed : feeds) {
    CheckResult result = CheckForUpdate(context, feed, beta);
    if (result.status == CheckStatus::kAvailable &&
        (best.status != CheckStatus::kAvailable || result.manifest->version > best.manifest->version)) {
      best = std::move(result);
    } else if (best.status != CheckStatus::kAvailable && result.status != CheckStatus::kError) {
      best = std::move(result);
    } else if (best.status == CheckStatus::kError && best.error.empty()) {
      best = std::move(result);
    }
  }
  return best;
}

void Save() {
  const fs::path file = REX_PATHS().config_file.Get();
  if (!file.empty()) (void)REX_SETTINGS().Save(file);
}

/** Shows the dialog until it has an answer, the worker says it's done, or the app quits. */
template <typename Done>
UpdateDialog::Choice Wait(rex::app::TitleApp& app, UpdateDialog& dialog, Done done) {
  while (app.RunFrame()) {
    const UpdateDialog::Choice choice = dialog.TakeChoice();
    if (choice != UpdateDialog::Choice::kNone) return choice;
    if (done()) return UpdateDialog::Choice::kNone;
  }
  return UpdateDialog::Choice::kLater;
}

/**
 * The exe's own path, taken before any swap: on Linux /proc/self/exe follows a rename, so asking
 * after the swap would name the old exe in .update/backup.
 */
fs::path ExePath() {
  static const fs::path path = rex::platform::GetExecutablePath();
  return path;
}

}  // namespace

bool PreviousVersionKept(const LauncherPaths& paths) { return CanRollback(MakeContext(paths, nullptr)); }

bool RestartWithSameArgs(const rex::CLIArgList& args) {
  std::vector<std::string> list;
  for (const std::string& arg : args.GetAll()) {
    // One-shot requests were handled by this copy; passing them on would repeat them.
    if (arg.starts_with("--updater.rollback_on_next_start") || arg.starts_with("--installer.run_wizard") ||
        arg.starts_with("--installer.verify_on_next_start") || arg.starts_with("--save_slots.choose_on_next_start") ||
        arg.starts_with("--save_slots.debug_pick")) {
      continue;
    }
    list.push_back(arg);
  }
  if (!RestartProgram(ExePath(), list)) {
    REXLOG_ERROR("launcher: couldn't restart {}", PathToUtf8(ExePath()));
    return false;
  }
  return true;
}

static bool RunStartupUpdatesWith(rex::app::TitleApp& app, LauncherWindow& window, UpdateDialog& dialog,
                                  std::optional<rex::ScopeGuard>& shown, const LauncherPaths& paths,
                                  const rex::CLIArgList& args) {
  (void)ExePath();  // Remember it before anything is swapped.
  std::unique_ptr<Transport> transport = MakeTransport();
  const UpdaterContext context = MakeContext(paths, transport.get());
  UpdaterSettings& settings = GetUpdaterSettings();
  const StartupReport report = FinishPending(context);
  REXLOG_INFO("updater: version {}, pending state {}", CurrentVersion().ToString(),
              static_cast<int>(report.state));

  rex::ui::IUISystem& ui = app.GetUI();
  const auto show = [&] {
    if (shown) return;
    window.Show();
    shown.emplace(ui.AddDialog(dialog));
  };
  const auto never = [] { return false; };

  // A rollback the player asked for in the settings.
  if (settings.rollback_on_next_start.Get()) {
    (void)REX_SETTINGS().Reset("updater.rollback_on_next_start");
    Save();
    std::string previous;
    if (CanRollback(context, &previous)) {
      if (auto rolled = Rollback(context)) {
        REXLOG_INFO("updater: rolled back to {}", previous);
        return RestartWithSameArgs(args);
      } else {
        REXLOG_ERROR("updater: rollback failed: {}", rolled.error());
      }
    }
    show();
    dialog.ShowNotice("No previous version", "There's no earlier version kept to go back to.");
    Wait(app, dialog, never);
  }

  if (report.state == StartupState::kRecovered) {
    show();
    dialog.ShowNotice(std::format("The update to {} was interrupted", report.to),
                      std::format("It was undone, so you're still on {}.{}", report.from,
                                  report.detail.empty() ? "" : " (" + report.detail + ")"));
    Wait(app, dialog, never);
  } else if (report.state == StartupState::kSuggestRollback) {
    show();
    dialog.ShowRollbackOffer(report.from, report.to);
    if (Wait(app, dialog, never) == UpdateDialog::Choice::kRollback) {
      auto rolled = Rollback(context);
      if (rolled) return RestartWithSameArgs(args);
      dialog.ShowFailed(rolled.error());
      Wait(app, dialog, never);
    } else {
      MarkHealthy(context, settings.keep_previous_version.Get());  // Don't ask again.
    }
  }

  // An update found by an earlier check.
  const auto cached = LoadCachedCheck(context);
  if (ShouldOfferCachedUpdate(cached, settings.check_on_startup.Get(), settings.skipped_version.Get())) {
    const bool in_place = CanWriteTo(paths.exe_dir);
    show();
    dialog.ShowOffer(cached->version, cached->notes, in_place);
    const UpdateDialog::Choice choice = Wait(app, dialog, never);
    if (choice == UpdateDialog::Choice::kSkip) {
      (void)settings.skipped_version.Set(rex::SettingLayer::kRuntime, cached->version);
      Save();
    } else if (choice == UpdateDialog::Choice::kUpdate && !in_place) {
      (void)OpenUrl(kReleasesPage);
    } else if (choice == UpdateDialog::Choice::kUpdate) {
      // Fetch the signed manifest again (the cache only says something was available), then
      // download, check and swap on a worker thread. Closing the window cancels the download;
      // a swap that has started finishes, but the game is only restarted if the window is open.
      std::atomic<bool> finished{false};
      std::atomic<bool> cancel{false};
      UpdateRun run;
      dialog.ShowWorking("Checking the update...", 0, 0);
      std::jthread worker([&] {
        CheckResult check = CheckFeeds(context);
        if (check.status != CheckStatus::kAvailable) {
          run.error = check.error.empty() ? "The update is no longer available." : check.error;
        } else {
          const std::string version = check.manifest->version.ToString();
          run = DownloadAndApply(context, check, cancel, [&](uint64_t done, uint64_t total) {
            dialog.ShowWorking(std::format("Downloading version {}...", version), done, total);
          });
        }
        finished = true;
      });
      bool window_open = true;
      while (!finished) {
        if (!app.RunFrame()) {
          window_open = false;
          cancel = true;
          break;
        }
      }
      worker.join();
      if (!window_open) return false;  // Quitting; an applied update starts next time.
      if (run.outcome == UpdateOutcome::kApplied) return RestartWithSameArgs(args);
      const std::string error = run.error.empty() ? std::string("The update was stopped.") : run.error;
      REXLOG_ERROR("updater: {}", error);
      dialog.ShowFailed(error);
      Wait(app, dialog, never);
    }
  }
  return false;
}

bool RunStartupUpdates(rex::app::TitleApp& app, LauncherWindow& window, const LauncherPaths& paths,
                       const rex::CLIArgList& args) {
  if (paths.recomp_launcher) {
    // No prompt, no rollback offer, and .update isn't even read: the launcher owns this folder.
    REXLOG_INFO("updater: off, Recomp Launcher updates this copy");
    return false;
  }
  UpdateDialog dialog;
  rex::ScopeGuard listening = app.GetUI().AddEventListener(dialog);
  std::optional<rex::ScopeGuard> shown;
  const bool restarting = RunStartupUpdatesWith(app, window, dialog, shown, paths, args);
  // Let the dialog close itself (Draw returns false) rather than pulling it out from under the UI;
  // the guard then has nothing left to remove.
  dialog.Close();
  for (int frame = 0; shown && !dialog.Gone() && frame < 100 && app.RunFrame(); ++frame) {
  }
  shown.reset();
  return restarting;
}

void StartBackgroundCheck(const LauncherPaths& paths) {
  if (paths.recomp_launcher) return;
  UpdaterSettings& settings = GetUpdaterSettings();
  if (!settings.check_on_startup.Get()) return;
  auto transport = std::shared_ptr<Transport>(MakeTransport());
  const UpdaterContext context = MakeContext(paths, transport.get());
  if (!CheckIsDue(context, settings.check_interval_hours.Get(), Now())) return;
  // Detached: a slow network must never hold up quitting. Results go to .update/check.toml,
  // written atomically, and are offered on the next start.
  std::thread([context, transport] {
    const CheckResult result = CheckFeeds(context);
    if (result.status == CheckStatus::kError) {
      REXLOG_WARN("updater: check failed: {}", result.error);
    } else {
      REXLOG_INFO("updater: check done, {}", result.status == CheckStatus::kAvailable
                                               ? "version " + result.manifest->version.ToString() + " available"
                                               : std::string("up to date"));
    }
    SaveCachedCheck(context, result, Now());
  }).detach();
}

std::jthread StartHealthTimer(const LauncherPaths& paths) {
  if (paths.recomp_launcher) return {};
  return std::jthread([paths](std::stop_token stop) {
    const auto deadline = std::chrono::steady_clock::now() + kHealthyAfter;
    while (std::chrono::steady_clock::now() < deadline) {
      if (stop.stop_requested()) return;
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    UpdaterContext context = MakeContext(paths, nullptr);
    MarkHealthy(context, GetUpdaterSettings().keep_previous_version.Get());
  });
}

}  // namespace eatlead::launcher
