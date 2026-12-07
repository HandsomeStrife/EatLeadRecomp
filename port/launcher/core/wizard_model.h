// eatlead launcher - the install wizard's state machine, without any drawing
//
// The ImGui dialog (ui/wizard_dialog.cpp) only renders the current page and forwards clicks.
// Everything that decides something lives here, so the whole flow runs in tests headless.

#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>

#include "disc_manifest.h"
#include "install_job.h"
#include "install_state.h"
#include "paths.h"
#include "preflight.h"
#include "probe.h"

namespace eatlead::launcher {

enum class WizardPage {
  kPreflight,   ///< Something about this PC needs attention first (old Windows, driver, GPU).
  kWelcome,     ///< Choose an ISO or a folder. Shows the last rejection, if any.
  kChecking,    ///< Identifying the pick (async, about a second).
  kOptions,     ///< Where to install, how, and the space check.
  kInstalling,  ///< Progress and Cancel.
  kProblems,    ///< Some files differ from every known dump: Retry, Install anyway, Back.
  kFailed,      ///< An error stopped the copy: Retry (resumes) or Back.
  kCancelled,   ///< Resume, Start over, or Back.
  kResume,      ///< At startup: an earlier copy didn't finish.
  kDone,        ///< Installed and verified: the update tick box and Play.
};

/** Longest install folder accepted (see TargetProblem). */
inline constexpr size_t kMaxTargetLength = 200;

enum class InstallChoice {
  kCopy,       ///< Copy into a folder (the default).
  kUseFolder,  ///< Use the picked folder where it is (folder sources).
  kUseImage,   ///< Play from the disc image without copying (image sources, advanced).
};

struct SpaceCheck {
  uint64_t needed = 0;     ///< Including the headroom.
  uint64_t available = 0;
  bool known = false;
  bool enough = true;
};

class WizardModel {
 public:
  /**
   * @param existing The current install.toml, if any.
   * @param health The startup check that sent the player here.
   */
  WizardModel(const DiscManifest& manifest, LauncherPaths paths,
              std::optional<InstallRecord> existing, HealthReport health);

  /** Shows these first, on the Preflight page. Call before the first Tick. */
  void SetPreflight(std::vector<PreflightIssue> issues);
  const std::vector<PreflightIssue>& PreflightIssues() const { return preflight_; }
  bool PreflightBlocks() const;
  void ContinueAfterPreflight();

  /** For tests: a pretend disk (free bytes at a path) and the extra space kept free. */
  void SetFreeSpaceProvider(std::function<std::optional<uint64_t>(const fs::path&)> provider,
                            uint64_t headroom) {
    free_space_ = std::move(provider);
    headroom_ = headroom;
    cache_.valid = false;
  }

  /** For tests: the next job cancels itself after this many files. */
  void CancelAfterFilesForTesting(int files) { cancel_after_files_ = files; }

  /** Looks for the game's disc image in these folders in the background. */
  void StartSearch(std::vector<fs::path> folders);
  bool Searching() const;
  const std::optional<fs::path>& Found() const { return found_; }
  void UseFound();
  ~WizardModel();

  /** Advances background work. Call every frame. */
  void Tick();
  WizardPage Page() const { return page_; }
  const DiscManifest& Manifest() const { return manifest_; }

  /** A note for the Welcome page: why the wizard opened, or why the last pick was refused. */
  const std::string& NoticeHeadline() const { return notice_headline_; }
  const std::string& NoticeDetail() const { return notice_detail_; }

  /** Hashes the installed game files in place (installer.verify_on_next_start, or a data error). */
  void BeginVerify(const InstallRecord& installed);
  bool IsVerifying() const { return verifying_.has_value(); }

  // Welcome and Checking.
  void PickSource(const fs::path& path);
  const fs::path& SourcePath() const { return source_path_; }
  bool SourceIsImage() const { return probe_ && probe_->is_image; }

  // Options.
  InstallChoice Choice() const { return choice_; }
  void SetChoice(InstallChoice choice);
  /** The folder the player chose (the copy target is EffectiveTarget). */
  const fs::path& TargetChoice() const { return target_choice_; }
  void SetTargetChoice(const fs::path& path);
  /** The folder files are copied into: the choice, or a new "Eat Lead" folder inside it when the
   * choice already holds other files. */
  fs::path EffectiveTarget() const;
  /** Empty, or why the target can't be used. */
  std::string TargetProblem() const;
  SpaceCheck Space() const;
  bool CanStart() const;
  void StartInstall();

  // Installing, Problems, Failed, Cancelled.
  const InstallJob* Job() const { return job_.get(); }
  void Cancel();
  void Resume();
  /** "Start over" deletes the copied files: it asks first (RequestStartOver, then StartOver). */
  void RequestStartOver();
  void CancelStartOver();
  bool ConfirmingStartOver() const { return confirming_start_over_; }
  void StartOver();
  /** After a cancelled verify: back to the game with the install untouched. */
  void BackToGame();
  void AcceptProblems();
  void Back();
  const InstallReport& Report() const { return report_; }

  // Done.
  bool CheckForUpdates() const { return check_updates_; }
  void SetCheckForUpdates(bool on) { check_updates_ = on; }
  /** The player pressed Play: saves install.toml. Returns an error text if that failed. */
  std::string Finish();
  bool Finished() const { return finished_; }
  const std::optional<InstallRecord>& Record() const { return record_; }

 private:
  void StartJob();
  void OnJobEnded();
  std::string SourceStamp() const;
  void Reject(std::string headline, std::string detail);
  InstallRecord BuildRecord() const;

  const DiscManifest& manifest_;
  LauncherPaths paths_;
  WizardPage page_ = WizardPage::kWelcome;
  std::string notice_headline_;
  std::string notice_detail_;

  fs::path source_path_;
  std::future<ProbeResult> probing_;
  std::optional<ProbeResult> probe_;

  InstallChoice choice_ = InstallChoice::kCopy;
  fs::path target_choice_;
  std::unique_ptr<InstallJob> job_;
  InstallReport report_;

  bool resume_after_probe_ = false;
  bool confirming_start_over_ = false;
  std::atomic<int> cancel_after_files_{0};
  std::function<std::optional<uint64_t>(const fs::path&)> free_space_;
  uint64_t headroom_ = kSpaceHeadroom;
  std::optional<InstallRecord> verifying_;

  // TargetProblem and Space touch the disk; the UI asks every frame, so they are cached briefly.
  struct TargetCache {
    fs::path target;
    InstallChoice choice = InstallChoice::kCopy;
    std::chrono::steady_clock::time_point when;
    std::string problem;
    SpaceCheck space;
    bool valid = false;
  };
  const TargetCache& Cached() const;
  std::string ComputeTargetProblem() const;
  SpaceCheck ComputeSpace() const;
  mutable TargetCache cache_;

  bool check_updates_ = true;
  bool finished_ = false;
  std::optional<InstallRecord> record_;
  std::optional<InstallRecord> existing_;

  std::vector<PreflightIssue> preflight_;
  std::atomic<bool> stop_search_{false};
  std::future<std::optional<fs::path>> searching_;
  std::optional<fs::path> found_;
};

}  // namespace eatlead::launcher
