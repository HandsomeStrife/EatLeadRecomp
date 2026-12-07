// eatlead launcher - install wizard state machine

#include "wizard_model.h"

#include "game_finder.h"

#include <chrono>
#include <algorithm>
#include <format>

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
        page_ = WizardPage::kResume;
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
  if (!preflight_.empty() && page_ == WizardPage::kWelcome) page_ = WizardPage::kPreflight;
}

bool WizardModel::PreflightBlocks() const {
  return std::ranges::any_of(preflight_, [](const PreflightIssue& i) { return i.severity == Severity::kBlocking; });
}

void WizardModel::ContinueAfterPreflight() {
  if (page_ == WizardPage::kPreflight) page_ = WizardPage::kWelcome;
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

void WizardModel::UseFound() {
  if (found_) PickSource(*found_);
}

void WizardModel::Reject(std::string headline, std::string detail) {
  notice_headline_ = std::move(headline);
  notice_detail_ = std::move(detail);
  probe_.reset();
  resume_after_probe_ = false;
  verifying_.reset();
  page_ = WizardPage::kWelcome;
}

void WizardModel::BeginVerify(const InstallRecord& installed) {
  verifying_ = installed;
  page_ = WizardPage::kWelcome;
  PickSource(installed.game_path);
}

void WizardModel::PickSource(const fs::path& path) {
  if (page_ != WizardPage::kWelcome && page_ != WizardPage::kResume) return;
  source_path_ = path;
  probe_.reset();
  notice_headline_.clear();
  notice_detail_.clear();
  const DiscManifest* manifest = &manifest_;
  probing_ = std::async(std::launch::async,
                        [path, manifest] { return ProbeSource(path, *manifest); });
  page_ = WizardPage::kChecking;
}

void WizardModel::Tick() {
  if (searching_.valid() && searching_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    found_ = searching_.get();
  }
  if (page_ == WizardPage::kChecking && probing_.valid() &&
      probing_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    ProbeResult result = probing_.get();
    if (!result.Ok()) {
      Reject(std::move(result.headline), std::move(result.detail));
      return;
    }
    probe_ = std::move(result);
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
    page_ = WizardPage::kOptions;
    return;
  }
  if (page_ == WizardPage::kInstalling && job_ &&
      (job_->Finished() || job_->State() == JobState::kNeedsDecision)) {
    OnJobEnded();
  }
}

void WizardModel::SetChoice(InstallChoice choice) {
  if (!probe_) return;
  if (choice == InstallChoice::kUseFolder && probe_->is_image) return;
  if (choice == InstallChoice::kUseImage && !probe_->is_image) return;
  choice_ = choice;
}

void WizardModel::SetTargetChoice(const fs::path& path) { target_choice_ = path; }

fs::path WizardModel::EffectiveTarget() const {
  std::error_code ec;
  if (!fs::exists(target_choice_, ec) || IsEmptyDir(target_choice_) || IsOurInstall(target_choice_)) {
    return target_choice_;
  }
  return target_choice_ / kSubfolderName;
}

std::string WizardModel::ComputeTargetProblem() const {
  if (choice_ != InstallChoice::kCopy) return {};
  if (target_choice_.empty()) return "Choose where to install the game.";
  std::error_code ec;
  const fs::path target = EffectiveTarget();
  if (fs::exists(target, ec) && !fs::is_directory(target, ec)) {
    return "That's a file, not a folder.";
  }
  if (fs::exists(target, ec) && !IsEmptyDir(target) && !IsOurInstall(target)) {
    return std::format("{} already has other files in it. Choose another folder.",
                       PathToUtf8(target));
  }
  if (!source_path_.empty() && (IsWithin(target, source_path_) || IsWithin(source_path_, target))) {
    return "The install folder can't be inside the folder you're installing from.";
  }
  // Windows paths past 260 characters fail without long-path support; the deepest game file adds
  // about 50 (its name plus ".partial").
  if (PathToUtf8(target).size() > kMaxTargetLength) {
    return "That folder's location is too long. Choose a folder closer to the top of the drive, "
           "for example C:\\Games.";
  }
  if (!CanWriteTo(target)) {
    return "The game can't write to that folder. Choose one in your user folder or on another "
           "drive.";
  }
  return {};
}

SpaceCheck WizardModel::ComputeSpace() const {
  SpaceCheck check;
  if (!probe_ || choice_ != InstallChoice::kCopy) return check;
  InstallPlan plan;
  plan.source = probe_->source.get();
  plan.manifest = &manifest_;
  plan.target = EffectiveTarget();
  plan.mode = InstallMode::kCopy;
  plan.source_stamp = SourceStamp();
  plan.headroom = headroom_;
  plan.free_space = free_space_;
  check.needed = BytesStillNeeded(plan) + plan.headroom;
  const auto free = FreeSpace(plan, plan.target);
  if (!free) return check;
  check.known = true;
  check.available = *free;
  check.enough = *free >= check.needed;
  return check;
}

const WizardModel::TargetCache& WizardModel::Cached() const {
  const auto now = std::chrono::steady_clock::now();
  if (!cache_.valid || cache_.target != target_choice_ || cache_.choice != choice_ ||
      now - cache_.when > std::chrono::seconds(2)) {
    cache_.target = target_choice_;
    cache_.choice = choice_;
    cache_.when = now;
    cache_.problem = ComputeTargetProblem();
    cache_.space = ComputeSpace();
    cache_.valid = true;
  }
  return cache_;
}

std::string WizardModel::TargetProblem() const { return Cached().problem; }

SpaceCheck WizardModel::Space() const { return Cached().space; }

bool WizardModel::CanStart() const {
  return page_ == WizardPage::kOptions && probe_ && TargetProblem().empty() && Space().enough;
}

std::string WizardModel::SourceStamp() const {
  if (!probe_) return {};
  if (const auto* image = dynamic_cast<const DiscImageSource*>(probe_->source.get())) {
    return std::format("image:{}:{}", image->ImageSize(), image->RootStamp());
  }
  return "folder";
}

void WizardModel::StartInstall() {
  cache_.valid = false;  // Decide on fresh numbers.
  if (!CanStart()) return;
  if (choice_ == InstallChoice::kCopy) {
    // Record the copy before it starts, so a crash is found and resumed on the next start.
    InstallRecord pending = BuildRecord();
    pending.files = 0;
    pending.bytes = 0;
    (void)pending.Save(paths_.InstallRecord());
  }
  StartJob();
}

void WizardModel::StartJob() {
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
  page_ = WizardPage::kInstalling;
}

void WizardModel::OnJobEnded() {
  report_ = job_->Report();
  switch (report_.state) {
    case JobState::kDone:
      page_ = WizardPage::kDone;
      break;
    case JobState::kNeedsDecision:
      page_ = WizardPage::kProblems;
      break;
    case JobState::kCancelled:
      page_ = WizardPage::kCancelled;
      break;
    case JobState::kFailed:
    default:
      page_ = WizardPage::kFailed;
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
  if (choice_ == InstallChoice::kCopy) {
    const fs::path target =
        page_ == WizardPage::kResume ? target_choice_ : EffectiveTarget();
    job_.reset();
    DeletePartialInstall(target, manifest_);
  }
  std::error_code ec;
  fs::remove(paths_.InstallRecord(), ec);
  job_.reset();
  probe_.reset();
  page_ = WizardPage::kWelcome;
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
  page_ = report_.state == JobState::kDone ? WizardPage::kDone : WizardPage::kFailed;
}

void WizardModel::Back() {
  switch (page_) {
    case WizardPage::kOptions:
    case WizardPage::kCancelled:
    case WizardPage::kFailed:
    case WizardPage::kProblems:
    case WizardPage::kResume:
      job_.reset();
      probe_.reset();
      verifying_.reset();
      page_ = WizardPage::kWelcome;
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
  InstallRecord record = BuildRecord();
  if (auto saved = record.Save(paths_.InstallRecord()); !saved) return saved.error();
  record_ = std::move(record);
  finished_ = true;
  return {};
}

}  // namespace eatlead::launcher
