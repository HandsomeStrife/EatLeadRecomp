// eatlead launcher - install wizard state machine

#include "wizard_model.h"

#include "game_finder.h"

#include <chrono>
#include <algorithm>
#include <format>
#include <utility>

namespace eatlead::launcher {

namespace {

constexpr std::string_view kSubfolderName = "Eat Lead";

bool IsEmptyDir(const fs::path& dir) {
  std::error_code ec;
  return fs::is_directory(dir, ec) && fs::directory_iterator(dir, ec) == fs::directory_iterator();
}

/** True when a folder is (or was being made into) one of our installs. */
bool IsOurInstall(const fs::path& dir) {
  return HasInstallMarker(dir) || FindPartialInstall(dir).present;
}

/** True when child is the same as, or inside, parent. */
bool IsWithin(const fs::path& child, const fs::path& parent) {
  std::error_code ec;
  const fs::path a = fs::weakly_canonical(child, ec);
  const fs::path b = fs::weakly_canonical(parent, ec);
  auto ai = a.begin(), bi = b.begin();
  for (; bi != b.end(); ++ai, ++bi) {
    if (ai == a.end() || *ai != *bi) return false;
  }
  return true;
}

}  // namespace

WizardModel::WizardModel(const DiscManifest& manifest, LauncherPaths paths,
                         std::optional<InstallRecord> existing, HealthReport health)
    : manifest_(manifest), paths_(std::move(paths)), existing_(std::move(existing)) {
  target_choice_ = paths_.DefaultGameDir();
  // Repairing or re-locating an existing copy goes back to where it was, not to a second copy.
  if (existing_ && existing_->kind == InstallKind::kCopy && !existing_->game_path.empty()) {
    target_choice_ = existing_->game_path;
  }
  switch (health.health) {
    case InstallHealth::kIncomplete:
      if (existing_ && existing_->kind == InstallKind::kCopy) {
        target_choice_ = existing_->game_path;
        source_path_ = existing_->source;
        repairing_ = existing_->files > 0;  // A repair keeps the old count in the pending record.
        SetPage(WizardPage::kResume);
      }
      break;
    case InstallHealth::kGameMissing:
      notice_headline_ = "The game files can't be found.";
      notice_detail_ = health.detail + " Choose them again, or install from your disc again.";
      break;
    case InstallHealth::kChanged:
      notice_headline_ = "The installed game files need checking.";
      notice_detail_ = health.detail + " Choose your disc image or folder to install again.";
      break;
    case InstallHealth::kOk:
    case InstallHealth::kNotInstalled:
      break;
  }
}

WizardModel::~WizardModel() {
  if (job_) job_->Cancel();
  stop_search_ = true;
}

void WizardModel::SetPreflight(std::vector<PreflightIssue> issues) {
  preflight_ = std::move(issues);
  if (!preflight_.empty() && page_ == WizardPage::kWelcome) SetPage(WizardPage::kPreflight);
}

bool WizardModel::PreflightBlocks() const {
  return std::ranges::any_of(preflight_, [](const PreflightIssue& i) { return i.severity == Severity::kBlocking; });
}

void WizardModel::ContinueAfterPreflight() {
  if (page_ == WizardPage::kPreflight) SetPage(WizardPage::kWelcome);
}

void WizardModel::StartSearch(std::vector<fs::path> folders) {
  const DiscManifest* manifest = &manifest_;
  std::atomic<bool>* stop = &stop_search_;
  searching_ = std::async(std::launch::async, [folders = std::move(folders), manifest, stop] {
    return FindGame(FindDiscImages(folders), *manifest, stop);
  });
}

bool WizardModel::Searching() const {
  return searching_.valid() && searching_.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

void WizardModel::CheckDiscDrives(DriveScanner scanner) {
  drive_scanner_ = std::move(scanner);
  if (drive_check_.valid()) {
    drive_check_again_ = true;
    return;
  }
  drive_check_ = std::async(std::launch::async,
                            [scan = drive_scanner_] { return FindUnreadableXboxDisc(scan()); });
}

void WizardModel::UseFound() {
  if (found_) PickSource(*found_);
}

void WizardModel::Reject(std::string headline, std::string detail) {
  notice_headline_ = std::move(headline);
  notice_detail_ = std::move(detail);
  DropProbe();
  resume_after_probe_ = false;
  verifying_.reset();
  SetPage(WizardPage::kWelcome);
}

void WizardModel::BeginVerify(const InstallRecord& installed) {
  verifying_ = installed;
  SetPage(WizardPage::kWelcome);
  PickSource(installed.game_path);
}

void WizardModel::PickSource(const fs::path& path) {
  if (page_ != WizardPage::kWelcome && page_ != WizardPage::kResume) return;
  source_path_ = path;
  DropProbe();
  notice_headline_.clear();
  notice_detail_.clear();
  const DiscManifest* manifest = &manifest_;
  probing_ = std::async(std::launch::async,
                        [path, manifest] { return ProbeSource(path, *manifest); });
  SetPage(WizardPage::kChecking);
}

void WizardModel::Tick() {
  StartRequestedInstall();
  if (searching_.valid() && searching_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    found_ = searching_.get();
  }
  if (iso_job_.valid() && iso_job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    const RecycleResult result = iso_job_.get();
    switch (result.outcome) {
      case RecycleOutcome::kRecycled:
        iso_state_ = IsoDeleteState::kNone;
        finished_ = true;
        break;
      case RecycleOutcome::kNotRecyclable:
        iso_state_ = IsoDeleteState::kAskPermanent;
        break;
      case RecycleOutcome::kFailed: {
        iso_state_ = IsoDeleteState::kFailed;
        std::error_code ec;
        iso_message_ =
            result.disk_problem
                ? std::format("Your game file was kept, because the installed game couldn't all be saved to "
                              "the disk ({}). Check that the drive is working. If the game has trouble "
                              "starting, use \"Open the install wizard\" in PC Settings to repair it.",
                              result.error)
            : !result.touched ? std::format("Your game file was left alone: {}. The game is installed.", result.error)
            : fs::exists(iso_identity_->path, ec)
                ? std::format("Your game file couldn't be deleted ({}), so it's still there. The game is "
                              "installed; you can delete the file yourself.",
                              result.error)
                : std::format("Your game file is gone, but not to the Recycle Bin as it should have ({}). "
                              "The game is installed.",
                              result.error);
        break;
      }
    }
  }
  if (drive_check_.valid() && drive_check_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    unreadable_disc_ = drive_check_.get();
    if (std::exchange(drive_check_again_, false)) CheckDiscDrives(std::move(drive_scanner_));
  }
  if (page_ == WizardPage::kChecking && probing_.valid() &&
      probing_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    ProbeResult result = probing_.get();
    if (!result.Ok()) {
      Reject(std::move(result.headline), std::move(result.detail));
      return;
    }
    probe_ = std::move(result);
    iso_identity_.reset();
    if (const auto* image = dynamic_cast<const DiscImageSource*>(probe_->source.get())) {
      // Who the install came from, to make sure that's the file a later delete would touch.
      std::error_code ec;
      const fs::path absolute = fs::absolute(source_path_, ec);
      if (!ec) iso_identity_ = IsoIdentity{absolute, image->ImageSize(), image->RootStamp(), FileStamp(absolute)};
    }
    // Folders default to "use where it is": they are already extracted.
    choice_ = probe_->is_image ? InstallChoice::kCopy : InstallChoice::kUseFolder;
    if (verifying_) {
      choice_ = probe_->is_image ? InstallChoice::kUseImage : InstallChoice::kUseFolder;
      StartJob();
      return;
    }
    if (resume_after_probe_) {
      resume_after_probe_ = false;
      choice_ = InstallChoice::kCopy;
      StartJob();
      return;
    }
    SetPage(WizardPage::kOptions);
    return;
  }
  if (page_ == WizardPage::kInstalling && job_ &&
      (job_->Finished() || job_->State() == JobState::kNeedsDecision)) {
    OnJobEnded();
  }
  if (page_ == WizardPage::kPreparingShaders && shader_prep_ && shader_prep_->Finished()) {
    EndShaderPrep(shader_prep_->Report());
  }
}

void WizardModel::SetChoice(InstallChoice choice) {
  if (!probe_) return;
  install_requested_ = false;  // Install was pressed for the old choice.
  if (choice == InstallChoice::kUseFolder && probe_->is_image) return;
  if (choice == InstallChoice::kUseImage && !probe_->is_image) return;
  choice_ = choice;
}

void WizardModel::SetPage(WizardPage page) {
  if (page != page_) ++page_changes_;
  page_ = page;
}

bool WizardModel::SetTargetChoice(const fs::path& path) {
  // Only while the player is choosing it: a picker result arriving after Install must not move an
  // install that is already under way.
  if (page_ != WizardPage::kOptions) return false;
  install_requested_ = false;  // Install was pressed for the old target.
  target_choice_ = path;
  return true;
}

WizardModel::PickToken WizardModel::BeginPick() const { return {page_, page_changes_}; }

bool WizardModel::PickStillWanted(const PickToken& token) const {
  return token.page == page_ && token.page_changes == page_changes_;
}

bool WizardModel::ApplyPickedSource(const PickToken& token, const fs::path& path) {
  if (!PickStillWanted(token)) return false;
  if (page_ != WizardPage::kWelcome && page_ != WizardPage::kResume) return false;
  PickSource(path);
  return true;
}

bool WizardModel::ApplyPickedTarget(const PickToken& token, const fs::path& path) {
  return PickStillWanted(token) && SetTargetChoice(path);
}

namespace {

fs::path EffectiveTargetFor(const fs::path& choice) {
  std::error_code ec;
  if (!fs::exists(choice, ec) || IsEmptyDir(choice) || IsOurInstall(choice)) return choice;
  return choice / kSubfolderName;
}

}  // namespace

fs::path WizardModel::EffectiveTarget() const { return EffectiveTargetFor(target_choice_); }

WizardModel::TargetSnapshot WizardModel::Snapshot() const {
  TargetSnapshot snapshot;
  snapshot.manifest = &manifest_;
  snapshot.source = probe_ ? probe_->source.get() : nullptr;
  snapshot.source_path = source_path_;
  snapshot.target_choice = target_choice_;
  snapshot.choice = choice_;
  snapshot.stamp = SourceStamp();
  snapshot.headroom = headroom_;
  snapshot.free_space = free_space_;
  snapshot.generation = generation_;
  return snapshot;
}

bool WizardModel::SameKey(const TargetSnapshot& a, const TargetSnapshot& b) {
  return a.source == b.source && a.target_choice == b.target_choice && a.choice == b.choice &&
         a.generation == b.generation;
}

TargetStatus WizardModel::ComputeTargetStatus(const TargetSnapshot& snapshot) {
  TargetStatus status;
  status.effective_target = EffectiveTargetFor(snapshot.target_choice);
  if (snapshot.choice != InstallChoice::kCopy) return status;
  const fs::path& target = status.effective_target;
  std::error_code ec;
  if (snapshot.target_choice.empty()) {
    status.problem = "Choose where to install the game.";
  } else if (fs::exists(target, ec) && !fs::is_directory(target, ec)) {
    status.problem = "That's a file, not a folder.";
  } else if (fs::exists(target, ec) && !IsEmptyDir(target) && !IsOurInstall(target)) {
    status.problem = std::format("{} already has other files in it. Choose another folder.", PathToUtf8(target));
  } else if (!snapshot.source_path.empty() &&
             (IsWithin(target, snapshot.source_path) || IsWithin(snapshot.source_path, target))) {
    status.problem = "The install folder can't be inside the folder you're installing from.";
  } else if (PathToUtf8(target).size() > kMaxTargetLength) {
    // Windows paths past 260 characters fail without long-path support; the deepest game file
    // adds about 50 (its name plus ".partial").
    status.problem = "That folder's location is too long. Choose a folder closer to the top of the drive, "
                     "for example C:\\Games.";
  } else if (!CanWriteTo(target)) {
    status.problem = "The game can't write to that folder. Choose one in your user folder or on another drive.";
  }
  if (!snapshot.source) return status;
  InstallPlan plan;
  plan.source = const_cast<GameSource*>(snapshot.source);  // Only Files() is read.
  plan.manifest = snapshot.manifest;
  plan.target = target;
  plan.mode = InstallMode::kCopy;
  plan.source_stamp = snapshot.stamp;
  plan.headroom = snapshot.headroom;
  plan.free_space = snapshot.free_space;
  status.space.needed = BytesStillNeeded(plan) + plan.headroom;
  if (const auto free = FreeSpace(plan, plan.target)) {
    status.space.known = true;
    status.space.available = *free;
    status.space.enough = *free >= status.space.needed;
  }
  return status;
}

const TargetStatus* WizardModel::PeekTargetStatus() const {
  const TargetSnapshot key = Snapshot();
  if (status_ && status_key_ && SameKey(*status_key_, key)) return &*status_;
  if (status_job_.valid() && status_job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    status_ = status_job_.get();
    status_key_ = job_key_;
    if (SameKey(*status_key_, key)) return &*status_;
  }
  if (!status_job_.valid()) {
    job_key_ = key;
    status_job_ = std::async(std::launch::async, [key] { return ComputeTargetStatus(key); });
  }
  return nullptr;
}

const TargetStatus& WizardModel::BlockingStatus() const {
  const TargetSnapshot key = Snapshot();
  if (status_ && status_key_ && SameKey(*status_key_, key)) return *status_;
  if (status_job_.valid()) {
    status_ = status_job_.get();
    status_key_ = job_key_;
    if (SameKey(*status_key_, key)) return *status_;
  }
  status_ = ComputeTargetStatus(key);
  status_key_ = key;
  return *status_;
}

void WizardModel::DropProbe() {
  // A background target check reads the probed source's file list: let it finish first.
  if (status_job_.valid()) status_job_.wait();
  status_job_ = {};
  job_key_.reset();
  status_.reset();
  status_key_.reset();
  probe_.reset();
}

std::string WizardModel::TargetProblem() const { return BlockingStatus().problem; }

SpaceCheck WizardModel::Space() const { return BlockingStatus().space; }

bool WizardModel::CanStartWith(const TargetStatus& status) const {
  return page_ == WizardPage::kOptions && probe_ && status.problem.empty() && status.space.enough;
}

bool WizardModel::CanStart() const { return CanStartWith(BlockingStatus()); }

std::string WizardModel::SourceStamp() const {
  if (!probe_) return {};
  if (const auto* image = dynamic_cast<const DiscImageSource*>(probe_->source.get())) {
    return std::format("image:{}:{}", image->ImageSize(), image->RootStamp());
  }
  return "folder";
}

void WizardModel::StartInstall() {
  if (page_ != WizardPage::kOptions) return;
  // Decide on fresh numbers, but never on the UI thread: the space check looks at every game file
  // already in the target (about 11,000 on a repair), which on a slow disk takes seconds. Tick
  // starts the copy once the background check for this target is in.
  ++generation_;
  install_requested_ = true;
  StartRequestedInstall();
}

void WizardModel::StartRequestedInstall() {
  if (!install_requested_) return;
  if (page_ != WizardPage::kOptions) {
    install_requested_ = false;
    return;
  }
  const TargetStatus* status = PeekTargetStatus();
  if (!status) return;  // Still being worked out.
  install_requested_ = false;
  if (!CanStartWith(*status)) return;  // The page shows why.
  if (choice_ == InstallChoice::kCopy) {
    const fs::path target = EffectiveTarget();
    // A repair: a finished install is there now (or was, per install.toml).
    repairing_ = HasInstallMarker(target) ||
                 (existing_ && existing_->kind == InstallKind::kCopy && existing_->files > 0 &&
                  fs::weakly_canonical(existing_->game_path) == fs::weakly_canonical(target));
    // Record the copy before it starts, so a crash is found and resumed on the next start. A
    // repair keeps the old file count, so the next start still knows it was one.
    InstallRecord pending = BuildRecord();
    pending.files = repairing_ ? std::max<uint64_t>(1, existing_ ? existing_->files : 1) : 0;
    pending.bytes = repairing_ && existing_ ? existing_->bytes : 0;
    (void)pending.Save(paths_.InstallRecord());
  }
  StartJob();
}

void WizardModel::StartJob() {
  ++job_serial_;
  InstallPlan plan;
  plan.source = probe_->source.get();
  plan.manifest = &manifest_;
  plan.mode = choice_ == InstallChoice::kCopy ? InstallMode::kCopy : InstallMode::kVerify;
  plan.target = plan.mode == InstallMode::kCopy ? EffectiveTarget() : fs::path();
  plan.source_stamp = SourceStamp();
  plan.headroom = headroom_;
  plan.free_space = free_space_;
  if (cancel_after_files_ > 0) {
    plan.after_file = [this] {
      if (--cancel_after_files_ == 0 && job_) job_->Cancel();
    };
  }
  job_.reset();
  job_ = std::make_unique<InstallJob>(std::move(plan));
  report_ = {};
  job_->Start();
  SetPage(WizardPage::kInstalling);
}

void WizardModel::OnJobEnded() {
  ++generation_;  // The disk changed.
  report_ = job_->Report();
  switch (report_.state) {
    case JobState::kDone:
      JobSucceeded();
      break;
    case JobState::kNeedsDecision:
      SetPage(WizardPage::kProblems);
      break;
    case JobState::kCancelled:
      SetPage(WizardPage::kCancelled);
      break;
    case JobState::kFailed:
    default:
      SetPage(WizardPage::kFailed);
      break;
  }
}

void WizardModel::Cancel() {
  if (page_ == WizardPage::kInstalling && job_) job_->Cancel();
}

void WizardModel::Resume() {
  if (page_ == WizardPage::kResume) {
    // Startup resume: the source has to be identified again first.
    resume_after_probe_ = true;
    PickSource(source_path_);
    return;
  }
  if ((page_ == WizardPage::kCancelled || page_ == WizardPage::kFailed ||
       page_ == WizardPage::kProblems) &&
      probe_) {
    StartJob();
  }
}

void WizardModel::RequestStartOver() {
  if (page_ == WizardPage::kCancelled || page_ == WizardPage::kResume) confirming_start_over_ = true;
}

void WizardModel::CancelStartOver() { confirming_start_over_ = false; }

void WizardModel::StartOver() {
  // Deleting hours of copying takes two deliberate steps.
  if (!confirming_start_over_) return;
  confirming_start_over_ = false;
  if (verifying_) {
    BackToGame();  // A verify never copied anything; there's nothing to start over.
    return;
  }
  std::error_code ec;
  if (choice_ == InstallChoice::kCopy) {
    const fs::path target =
        page_ == WizardPage::kResume ? target_choice_ : EffectiveTarget();
    job_.reset();
    if (repairing_) {
      // Repairing a finished install: keep its files (the next copy replaces them one by one);
      // only the resume log and half-written files go.
      DeleteResumeState(target, manifest_);
      ++generation_;
      DropProbe();
      SetPage(WizardPage::kWelcome);
      return;
    }
    DeletePartialInstall(target, manifest_);
  }
  fs::remove(paths_.InstallRecord(), ec);
  job_.reset();
  DropProbe();
  SetPage(WizardPage::kWelcome);
}

void WizardModel::BackToGame() {
  // A cancelled verify: the install is left exactly as it was.
  if (!verifying_) return;
  job_.reset();
  record_ = *verifying_;
  finished_ = true;
}

void WizardModel::AcceptProblems() {
  if (page_ != WizardPage::kProblems || !job_) return;
  job_->AcceptProblems();
  report_ = job_->Report();
  if (report_.state == JobState::kDone) {
    JobSucceeded();
  } else {
    SetPage(WizardPage::kFailed);
  }
}

void WizardModel::JobSucceeded() {
  // The record the game will start from: what Finish saves (or the verified install as it is).
  const InstallRecord record = verifying_ ? *verifying_ : BuildRecord();
  std::optional<ShaderPrepPlan> plan = shader_planner_ ? shader_planner_(record) : std::nullopt;
  if (!plan) {
    SetPage(WizardPage::kDone);
    return;
  }
  shader_prep_ = std::make_unique<ShaderPrepJob>(std::move(*plan));
  shader_prep_attempted_ = true;
  ++shader_prep_serial_;
  shader_summary_.clear();
  shader_prep_started_ = std::chrono::steady_clock::now();
  shader_prep_->Start();
  SetPage(WizardPage::kPreparingShaders);
}

void WizardModel::EndShaderPrep(ShaderPrepReport report) {
  shader_summary_ = report.Summary();
  shader_report_ = std::move(report);
  SetPage(WizardPage::kDone);
}

QuitPlacement QuitPlacementFor(WizardPage page) {
  switch (page) {
    case WizardPage::kWelcome:
    case WizardPage::kPreflight: return QuitPlacement::kFooterLink;
    case WizardPage::kPreparingShaders: return QuitPlacement::kPageButton;
    default: return QuitPlacement::kNone;
  }
}

bool WizardModel::CanSkipShaderPrep(std::chrono::steady_clock::time_point now) const {
  return page_ == WizardPage::kPreparingShaders && now - shader_prep_started_ >= kShaderPrepSkipAfter;
}

void WizardModel::SkipShaderPrep(std::chrono::steady_clock::time_point now) {
  if (!CanSkipShaderPrep(now)) return;
  shader_prep_->Cancel();
  ShaderPrepReport report;
  report.state = PrepState::kCancelled;
  EndShaderPrep(std::move(report));
}

void WizardModel::Back() {
  switch (page_) {
    case WizardPage::kOptions:
    case WizardPage::kCancelled:
    case WizardPage::kFailed:
    case WizardPage::kProblems:
    case WizardPage::kResume:
      job_.reset();
      DropProbe();
      verifying_.reset();
      SetPage(WizardPage::kWelcome);
      break;
    default:
      break;
  }
}

InstallRecord WizardModel::BuildRecord() const {
  InstallRecord record;
  switch (choice_) {
    case InstallChoice::kCopy:
      record.kind = InstallKind::kCopy;
      record.game_path = EffectiveTarget();
      break;
    case InstallChoice::kUseFolder:
      record.kind = InstallKind::kFolder;
      record.game_path = source_path_;
      break;
    case InstallChoice::kUseImage:
      record.kind = InstallKind::kImage;
      record.game_path = source_path_;
      break;
  }
  std::error_code ec;
  record.game_path = fs::absolute(record.game_path, ec);
  record.source = fs::absolute(source_path_, ec);
  record.manifest_id = manifest_.Id();
  record.files = report_.files;
  record.bytes = report_.bytes;
  record.override_accepted = report_.override_accepted;
  record.mismatched = report_.mismatched;
  record.missing = report_.missing;
  if (record.kind == InstallKind::kImage) {
    record.stamp_size = fs::file_size(record.game_path, ec);
    record.stamp_time = FileStamp(record.game_path);
  }
  record.installed_at = NowUtc();
  return record;
}

std::string WizardModel::Finish() {
  if (page_ != WizardPage::kDone) return "The installation isn't finished.";
  if (verifying_) {
    // A verify keeps the install as it is; it only records what was accepted.
    InstallRecord record = *verifying_;
    record.mismatched = report_.mismatched;
    record.missing = report_.missing;
    record.override_accepted = report_.override_accepted;
    if (auto saved = record.Save(paths_.InstallRecord()); !saved) return saved.error();
    record_ = std::move(record);
    finished_ = true;
    return {};
  }
  if (iso_state_ == IsoDeleteState::kFailed) {
    finished_ = true;  // Play again after a failed delete: the install itself is done.
    return {};
  }
  if (iso_state_ != IsoDeleteState::kNone) return {};  // Deleting, or waiting for an answer.
  InstallRecord record = BuildRecord();
  if (auto saved = record.Save(paths_.InstallRecord()); !saved) return saved.error();
  record_ = std::move(record);
  if (!delete_iso_ || !DeleteIsoOffer()) {
    finished_ = true;
    return {};
  }
  // The install is saved: whatever happens to the file from here can't undo it.
  probe_->source.reset();  // Close the image, or Windows won't let it go.
  iso_state_ = IsoDeleteState::kWorking;
  iso_job_ = std::async(std::launch::async, [identity = *iso_identity_, recycle = iso_remover_.recycle,
                                              target = record_->game_path, manifest = &manifest_] {
    // The copy was checked as it was read, but not yet flushed to the disk: make sure it's there
    // before the only other copy goes.
    if (const std::string error = FlushInstalledFiles(target, *manifest); !error.empty()) {
      return RecycleResult{RecycleOutcome::kFailed, error, false, true};
    }
    if (const std::string why = WhyNotSameIso(identity); !why.empty()) {
      return RecycleResult{RecycleOutcome::kFailed, "it isn't the file the game was installed from: " + why, false};
    }
    return recycle(identity.path);
  });
  return {};
}

std::optional<WizardModel::IsoOffer> WizardModel::DeleteIsoOffer() const {
  if (page_ != WizardPage::kDone || verifying_ || choice_ != InstallChoice::kCopy || !iso_identity_ ||
      !probe_ || !probe_->is_image) {
    return std::nullopt;
  }
  // Every file checked in this run: a resumed copy took some files on trust from the journal.
  if (report_.state != JobState::kDone || report_.resumed || report_.override_accepted ||
      !report_.mismatched.empty() || !report_.missing.empty() || report_.files == 0) {
    return std::nullopt;
  }
  return IsoOffer{PathToUtf8(iso_identity_->path.filename()), iso_identity_->size};
}

void WizardModel::AnswerPermanentDelete(bool delete_it) {
  if (iso_state_ != IsoDeleteState::kAskPermanent) return;
  if (!delete_it) {
    iso_state_ = IsoDeleteState::kNone;
    finished_ = true;
    return;
  }
  // Checked again: the question may have sat on screen for a while.
  std::string error;
  if (const std::string why = WhyNotSameIso(*iso_identity_); !why.empty()) {
    error = "it isn't the file the game was installed from: " + why;
  } else {
    error = iso_remover_.remove(iso_identity_->path);
  }
  if (error.empty()) {
    iso_state_ = IsoDeleteState::kNone;
    finished_ = true;
    return;
  }
  iso_state_ = IsoDeleteState::kFailed;
  iso_message_ = std::format("Your game file couldn't be deleted ({}), so it's still there. The game is "
                             "installed; you can delete the file yourself.",
                             error);
}

}  // namespace eatlead::launcher
