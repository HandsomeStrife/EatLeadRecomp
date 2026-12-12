// eatlead launcher - the install wizard's state machine, without any drawing
//
// The ImGui dialog (ui/wizard_dialog.cpp) only renders the current page and forwards clicks.
// Everything that decides something lives here, so the whole flow runs in tests headless.

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>

#include "disc_manifest.h"
#include "install_job.h"
#include "install_state.h"
#include "iso_cleanup.h"
#include "optical_disc.h"
#include "paths.h"
#include "preflight.h"
#include "probe.h"
#include "shader_prep_job.h"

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
  kPreparingShaders,  ///< After installing or verifying: rebuild the shader cache (a few seconds).
  kDone,        ///< Installed and verified: the update tick box and Play.
};

/** How long the shader page runs before it offers Skip, so a stalled read can't trap the player. */
inline constexpr std::chrono::seconds kShaderPrepSkipAfter{10};

/**
 * Where a page offers Quit. The shader page has a real button, like the startup dialog's: it runs
 * with nothing else to press until Skip appears. Welcome and preflight keep the footer's small link.
 * Every other page has its own way out (Cancel, Back, Play). An open picker adds the link anywhere.
 */
enum class QuitPlacement { kNone, kFooterLink, kPageButton };
QuitPlacement QuitPlacementFor(WizardPage page);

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

/** Where the files would go and whether they fit, worked out off the UI thread. */
struct TargetStatus {
  fs::path effective_target;
  std::string problem;  ///< Empty when the target is usable.
  SpaceCheck space;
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
    ++generation_;
  }

  /** For tests: the next job cancels itself after this many files. */
  void CancelAfterFilesForTesting(int files) { cancel_after_files_ = files; }

  /** Looks for the game's disc image in these folders in the background. */
  void StartSearch(std::vector<fs::path> folders);
  bool Searching() const;
  const std::optional<fs::path>& Found() const { return found_; }
  void UseFound();
  ~WizardModel();

  using DriveScanner = std::function<std::vector<OpticalVolume>()>;
  /**
   * Looks in the PC's own disc drives, in the background, for an Xbox 360 disc they can't read.
   * Call when the wizard opens and when a disc goes in or comes out; a call while one is running
   * runs it again afterwards, so a change is never missed.
   */
  void CheckDiscDrives(DriveScanner scanner = ScanOpticalDrives);
  /** The Xbox 360 disc found in a drive at the last check, to explain on the Welcome page. */
  const std::optional<DiscInDrive>& DiscToExplain() const { return disc_to_explain_; }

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
  /** Only on the Options page (false, and nothing changes, anywhere else). */
  bool SetTargetChoice(const fs::path& path);

  /**
   * Where the wizard was when a native picker opened. The picker isn't modal on every platform, so
   * the wizard may have moved on (or gone round to the same page again) by the time it returns.
   */
  struct PickToken {
    WizardPage page = WizardPage::kWelcome;
    uint64_t page_changes = 0;
  };
  PickToken BeginPick() const;
  /** True while the wizard is still where the picker was opened. */
  bool PickStillWanted(const PickToken& token) const;
  /** Apply a picker's result, or drop it (false) when the wizard has moved on since. */
  bool ApplyPickedSource(const PickToken& token, const fs::path& path);
  bool ApplyPickedTarget(const PickToken& token, const fs::path& path);
  /** The folder files are copied into: the choice, or a new "Eat Lead" folder inside it when the
   * choice already holds other files. */
  fs::path EffectiveTarget() const;
  /** Empty, or why the target can't be used. */
  std::string TargetProblem() const;
  SpaceCheck Space() const;
  bool CanStart() const;
  /**
   * The target check for the UI: never blocks. Returns null while it is being worked out on a
   * background thread (the first time, and after the target, the choice or the disk changed).
   * TargetProblem, Space and CanStart give the same answers but wait for them: tests only, never
   * the UI thread.
   */
  const TargetStatus* PeekTargetStatus() const;
  bool CanStartWith(const TargetStatus& status) const;
  /** Works the target check out again (after the player freed some space). */
  void RecheckTarget() { ++generation_; }
  /** True when this copy is repairing an install that was complete before (see StartOver). */
  bool RepairingExisting() const { return repairing_; }
  /**
   * Install: starts the copy once a fresh target check (on a background thread) says it can, so
   * the UI thread never waits on it. Tick does the rest; until then InstallRequested() is true.
   */
  void StartInstall();
  bool InstallRequested() const { return install_requested_; }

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
  /** Counts install and check jobs started, so a page can tell a new job from the last one. */
  uint64_t JobSerial() const { return job_serial_; }

  // Done: offering to delete the disc image the copy came from (unticked unless the player ticks).
  struct IsoOffer {
    std::string name;
    uint64_t size = 0;
  };
  /**
   * The offer, only for a fresh copy from a disc image in which every file was checked and matched
   * in this run (not a folder, not a resumed copy, nothing accepted as damaged).
   */
  std::optional<IsoOffer> DeleteIsoOffer() const;
  void SetDeleteIso(bool yes) { delete_iso_ = yes; }
  bool DeleteIso() const { return delete_iso_; }
  enum class IsoDeleteState {
    kNone,
    kWorking,       ///< Checking it's the same file, then moving it to the Recycle Bin.
    kAskPermanent,  ///< It can't go to the Recycle Bin: delete it for good, or keep it?
    kFailed,        ///< Left where it was; IsoMessage says why. Play finishes.
  };
  IsoDeleteState IsoState() const { return iso_state_; }
  const std::string& IsoMessage() const { return iso_message_; }
  /** After kAskPermanent: true deletes it for good, false keeps it. */
  void AnswerPermanentDelete(bool delete_it);
  /** For tests: a pretend Recycle Bin and delete. */
  void SetIsoRemover(IsoRemover remover) { iso_remover_ = std::move(remover); }

  // Preparing shaders.
  /**
   * Gives the plan for preparing shaders for an install (or nothing, to go straight to Done: no
   * shader cache lock, say). Without one the page is skipped.
   */
  using ShaderPlanner = std::function<std::optional<ShaderPrepPlan>(const InstallRecord&)>;
  void SetShaderPlanner(ShaderPlanner planner) { shader_planner_ = std::move(planner); }
  const ShaderPrepJob* ShaderPrep() const { return shader_prep_.get(); }
  /** True once preparation ran (or was skipped) in this wizard: the start doesn't run it again. */
  bool ShaderPrepAttempted() const { return shader_prep_attempted_; }
  /** Counts shader preparations started, for the page's time-left. */
  uint64_t ShaderPrepSerial() const { return shader_prep_serial_; }
  /** The page's one line about how it went, once it finished. */
  const std::string& ShaderPrepSummary() const { return shader_summary_; }
  const ShaderPrepReport& ShaderPrepResult() const { return shader_report_; }
  bool CanSkipShaderPrep(std::chrono::steady_clock::time_point now) const;
  /** Skip: leaves the job to stop on its own and goes to Done. Nothing is stamped. */
  void SkipShaderPrep(std::chrono::steady_clock::time_point now);

  // Done.
  bool CheckForUpdates() const { return check_updates_; }
  /** Recomp Launcher started the game and updates it: Done has no update checkbox. */
  bool UpdatesByRecompLauncher() const { return paths_.recomp_launcher; }
  void SetCheckForUpdates(bool on) { check_updates_ = on; }
  /** The player pressed Play: saves install.toml. Returns an error text if that failed. */
  std::string Finish();
  bool Finished() const { return finished_; }
  const std::optional<InstallRecord>& Record() const { return record_; }

 private:
  void SetPage(WizardPage page);
  void StartJob();
  void OnJobEnded();
  void StartRequestedInstall();
  /** The job finished well: prepare shaders, or go to Done. */
  void JobSucceeded();
  void EndShaderPrep(ShaderPrepReport report);
  std::string SourceStamp() const;
  void Reject(std::string headline, std::string detail);
  InstallRecord BuildRecord() const;

  const DiscManifest& manifest_;
  LauncherPaths paths_;
  WizardPage page_ = WizardPage::kWelcome;
  uint64_t page_changes_ = 0;  // Every page change, so a stale picker result can be recognised.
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

  // The target check touches thousands of files, so it runs on a background thread and only again
  // when something it depends on changes (see PeekTargetStatus).
  struct TargetSnapshot {
    const DiscManifest* manifest = nullptr;
    const GameSource* source = nullptr;
    fs::path source_path;
    fs::path target_choice;
    InstallChoice choice = InstallChoice::kCopy;
    std::string stamp;
    uint64_t headroom = 0;
    std::function<std::optional<uint64_t>(const fs::path&)> free_space;
    uint64_t generation = 0;
  };
  TargetSnapshot Snapshot() const;
  void DropProbe();
  static TargetStatus ComputeTargetStatus(const TargetSnapshot& snapshot);
  static bool SameKey(const TargetSnapshot& a, const TargetSnapshot& b);
  const TargetStatus& BlockingStatus() const;
  mutable std::optional<TargetSnapshot> status_key_;
  mutable std::optional<TargetStatus> status_;
  mutable std::optional<TargetSnapshot> job_key_;
  mutable std::future<TargetStatus> status_job_;
  uint64_t generation_ = 0;
  bool repairing_ = false;
  bool install_requested_ = false;

  ShaderPlanner shader_planner_;
  std::unique_ptr<ShaderPrepJob> shader_prep_;
  std::chrono::steady_clock::time_point shader_prep_started_;
  bool shader_prep_attempted_ = false;
  std::string shader_summary_;
  ShaderPrepReport shader_report_;

  bool check_updates_ = true;
  bool finished_ = false;
  std::optional<InstallRecord> record_;
  std::optional<InstallRecord> existing_;

  std::vector<PreflightIssue> preflight_;
  std::atomic<bool> stop_search_{false};
  std::future<std::optional<fs::path>> searching_;
  std::optional<fs::path> found_;
  DriveScanner drive_scanner_;
  std::future<std::optional<DiscInDrive>> drive_check_;
  bool drive_check_again_ = false;
  std::optional<DiscInDrive> disc_to_explain_;

  std::optional<IsoIdentity> iso_identity_;  ///< The image as it was when probed.
  bool delete_iso_ = false;
  IsoDeleteState iso_state_ = IsoDeleteState::kNone;
  std::string iso_message_;
  IsoRemover iso_remover_ = SystemIsoRemover();
  std::future<RecycleResult> iso_job_;
  uint64_t job_serial_ = 0;
  uint64_t shader_prep_serial_ = 0;
};

}  // namespace eatlead::launcher
