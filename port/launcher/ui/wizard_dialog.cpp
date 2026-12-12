// eatlead launcher - install wizard dialog

#include "wizard_dialog.h"

#include <algorithm>
#include <chrono>
#include <format>

#include <imgui.h>
#include <imgui_internal.h>

#include <rex/logging/log_category.h>

#include "core/progress_estimate.h"

namespace eatlead::launcher {

namespace {

constexpr float kBigButtonHeight = 52.0f;

std::string Gb(uint64_t bytes) { return std::format("{:.1f} GB", bytes / 1e9); }

std::string FileName(const fs::path& path) { return PathToUtf8(path.filename()); }

void Good(const std::string& text) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.9f, 0.55f, 1.0f));
  ImGui::TextWrapped("%s", text.c_str());
  ImGui::PopStyleColor();
}

void FileList(const char* title, const std::vector<std::string>& files) {
  if (files.empty()) return;
  ImGui::Text("%s (%zu):", title, files.size());
  ImGui::BeginChild(title, ImVec2(0, 110 * UiScale()), ImGuiChildFlags_Borders);
  for (const std::string& file : files) ImGui::TextUnformatted(file.c_str());
  ImGui::EndChild();
}

}  // namespace

PickRequest WizardDialog::TakePickRequest() {
  std::lock_guard lock(mutex_);
  return std::exchange(pick_, PickRequest::kNone);
}

std::string WizardDialog::TakeLink() {
  std::lock_guard lock(mutex_);
  return std::exchange(link_, std::string());
}

void WizardDialog::SetReportResult(std::string message) {
  std::lock_guard lock(mutex_);
  report_result_ = std::move(message);
}

void WizardDialog::OnUIEvent(const rex::ui::UIEvent& event) {
  if (const auto* drop = event.As<rex::ui::FileDropEvent>()) {
    std::lock_guard lock(mutex_);
    dropped_ = drop->GetFilename();
  }
}

void WizardDialog::BeginPick(PickRequest request) {
  std::lock_guard lock(mutex_);
  pick_wait_.Begin(request, model_.BeginPick(), PickWait::Clock::now());
  picker_window_ = show_picker_ = close_picker_window_ = false;
}

bool WizardDialog::ObservePicker(bool picker_window) {
  std::lock_guard lock(mutex_);
  picker_window_ = picker_window;
  pick_wait_.Observe(picker_window, PickWait::Clock::now());
  return pick_wait_.Active();
}

bool WizardDialog::ApplyPick(PickRequest request, const fs::path& path) {
  std::lock_guard lock(mutex_);
  const std::optional<WizardModel::PickToken> token = pick_wait_.Finish(request);
  if (path.empty()) return false;
  bool applied = false;
  if (token) {
    switch (request) {
      case PickRequest::kImage:
      case PickRequest::kFolder:
        applied = model_.ApplyPickedSource(*token, path);
        break;
      case PickRequest::kTarget:
        applied = model_.ApplyPickedTarget(*token, path);
        break;
      default:
        break;
    }
  }
  if (!applied) REXLOG_INFO("wizard: dropped a file choice made after the wizard moved on");
  return applied;
}

bool WizardDialog::TakeShowPicker() {
  std::lock_guard lock(mutex_);
  return std::exchange(show_picker_, false);
}

bool WizardDialog::TakeClosePicker() {
  std::lock_guard lock(mutex_);
  return std::exchange(close_picker_window_, false);
}

void WizardDialog::DrawPickerNotice() {
  if (pick_wait_.ShowNoWindowHelp()) {
    // The picker never appeared (or vanished): don't leave the player waiting on it.
    Warning("The file window didn't open. You can paste where your file is here instead:");
    const std::optional<PickRequest> request = pick_wait_.Request();
    ImGui::PushID("no_window");
    DrawPathEntry("Type or paste where it is:", request == PickRequest::kTarget ? PickRequest::kTarget : PickRequest::kImage);
    ImGui::PopID();
  } else {
    Warning("A file window is open. Choose your file there, or close it.");
    if (Button("Show it")) show_picker_ = true;
    ImGui::SameLine();
  }
  // Always ends the wait, whether or not there is a window to close.
  if (Button("Close it")) close_picker_window_ = pick_wait_.Close(picker_window_);
  ImGui::Spacing();
  ImGui::Separator();
}

bool WizardDialog::BigButton(const char* label, bool enabled) {
  const float scale = UiScale();
  ImGui::SetWindowFontScale(1.4f * scale);
  ImGui::BeginDisabled(!enabled);
  const float width = std::max(220.0f * scale, ImGui::CalcTextSize(label).x + 48.0f * scale);
  const bool pressed = Clicked(ImGui::Button(label, ImVec2(width, kBigButtonHeight * scale))) && enabled;
  ImGui::EndDisabled();
  ImGui::SetWindowFontScale(BaseFontScale());
  return pressed;
}

bool WizardDialog::LinkButton(const char* label) {
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.75f, 1.0f, 1.0f));
  const bool pressed = Clicked(ImGui::Button(label));
  ImGui::PopStyleColor(2);
  return pressed;
}

bool WizardDialog::Draw(ImGuiIO& io) {
  std::lock_guard lock(mutex_);
  BeginLatchedFrame(io);
  model_.Tick();
  // A file dropped while a picker is open waits for the picker to close.
  if (dropped_ && !pick_wait_.Active()) {
    const fs::path path = *std::exchange(dropped_, std::nullopt);
    if (model_.Page() == WizardPage::kOptions) model_.Back();
    if (model_.Page() == WizardPage::kWelcome || model_.Page() == WizardPage::kResume) {
      model_.PickSource(path);
    }
  }
  if (model_.Finished() || quit_) return false;
  if (model_.Page() != logged_page_ || model_.Found().has_value() != logged_found_) {
    // Page changes go to the log, so a run can be followed without screenshots.
    logged_page_ = model_.Page();
    logged_found_ = model_.Found().has_value();
    REXLOG_INFO("wizard: page {}{}{}", static_cast<int>(*logged_page_), logged_found_ ? ", game file found" : "",
                model_.NoticeHeadline().empty() ? "" : ", notice: " + model_.NoticeHeadline());
  }
  if (const std::optional<DiscInDrive>& disc = model_.DiscToExplain();
      (disc ? disc->root : fs::path()) != logged_disc_) {
    logged_disc_ = disc ? disc->root : fs::path();
    if (disc) {
      REXLOG_INFO("wizard: {} in {} (label \"{}\"{}{})", disc->kind == DriveDisc::kMountedImage
                      ? "the game's image is mounted" : "an Xbox 360 disc the drive can't read is",
                  disc->DriveName(), disc->label, disc->backing_file.empty() ? "" : ", from ",
                  PathToUtf8(disc->backing_file));
    }
  }
  BeginPanel(io, "##eatlead_wizard");

  // While a native picker is open the pages are modal to it. The notice and the footer's Quit stay
  // live, so a picker that never appears can't trap the player.
  if (pick_wait_.Active()) DrawPickerNotice();
  const bool picking = pick_wait_.Active();
  SetInputBlocked(picking);
  ImGui::BeginDisabled(picking);
  switch (model_.Page()) {
    case WizardPage::kPreflight: DrawPreflight(); break;
    case WizardPage::kWelcome: DrawWelcome(); break;
    case WizardPage::kChecking: DrawChecking(); break;
    case WizardPage::kOptions: DrawOptions(); break;
    case WizardPage::kInstalling: DrawInstalling(); break;
    case WizardPage::kProblems: DrawProblems(); break;
    case WizardPage::kFailed: DrawFailed(); break;
    case WizardPage::kCancelled: DrawCancelled(); break;
    case WizardPage::kResume: DrawResume(); break;
    case WizardPage::kPreparingShaders: DrawPreparingShaders(); break;
    case WizardPage::kDone: DrawDone(); break;
  }
  ImGui::EndDisabled();
  SetInputBlocked(false);
  DrawFooter();

  EndPanel();
  return !model_.Finished() && !quit_;
}

void WizardDialog::DrawFooter() {
  ImGui::Spacing();
  ImGui::Separator();
  const bool picking = pick_wait_.Active();
  ImGui::BeginDisabled(picking);  // The report waits for the picker; Quit doesn't.
  if (LinkButton("Report a problem") && !picking) pick_ = PickRequest::kReport;
  ImGui::EndDisabled();
  if (QuitPlacementFor(model_.Page()) == QuitPlacement::kFooterLink || (picking && pick_wait_.QuitEnabled())) {
    ImGui::SameLine();
    if (LinkButton("Quit")) quit_ = true;
  }
  if (!report_result_.empty()) Wrapped(report_result_);
}

void WizardDialog::DrawPathEntry(const char* label, PickRequest kind) {
  ImGui::TextDisabled("%s", label);
  ImGui::SetNextItemWidth(-120.0f * UiScale());
  const bool focused_before = text_focused_;
  ImGui::PushID(static_cast<int>(kind));
  bool entered = ImGui::InputText("##typed_path", typed_path_.data(), typed_path_.size(),
                                  ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::PopID();
  text_focused_ = ImGui::IsItemActive();
  entered = entered || (EnterThisFrame() && (focused_before || text_focused_));
  if (Clicked(false)) ImGui::SetKeyboardFocusHere(-1);
  ImGui::SameLine();
  if ((Clicked(ImGui::Button("Use", ImVec2(110 * UiScale(), 0))) || entered) && typed_path_[0]) {
    const fs::path path = PathFromUtf8(typed_path_.data());
    pick_wait_.Abandon();  // A typed path replaces any picker still being waited for.
    if (kind == PickRequest::kTarget) {
      model_.SetTargetChoice(path);
    } else {
      model_.PickSource(path);
    }
    typed_path_[0] = 0;
    text_focused_ = false;
    ImGui::ClearActiveID();
  }
}

void WizardDialog::DrawPreflight() {
  const bool blocks = model_.PreflightBlocks();
  Heading(blocks ? "This PC needs attention first" : "Before we start");
  for (const PreflightIssue& issue : model_.PreflightIssues()) {
    Warning(issue.headline);
    Wrapped(issue.detail);
    if (!issue.link.empty() && LinkButton(issue.link_label.c_str())) {
      link_ = issue.link;
      pick_ = PickRequest::kOpenLink;
    }
    ImGui::Spacing();
  }
  if (blocks) {
    Wrapped("The game probably won't start until this is fixed.");
    if (BigButton("Quit")) quit_ = true;
    ImGui::SameLine();
    if (Button("Try anyway")) model_.ContinueAfterPreflight();
  } else if (BigButton("Continue")) {
    model_.ContinueAfterPreflight();
  }
}

void WizardDialog::DrawWelcome() {
  Heading("Let's set up Eat Lead");
  Wrapped("You'll need a copy of your own Xbox 360 disc of Eat Lead: The Return of Matt Hazard, "
          "saved on this PC as a file ending in .iso.");
  ImGui::Spacing();
  if (!model_.NoticeHeadline().empty()) {
    Warning(model_.NoticeHeadline());
    Wrapped(model_.NoticeDetail());
    ImGui::Spacing();
  }
  if (const std::optional<DiscInDrive>& disc = model_.DiscToExplain()) {
    Warning(DiscHeadline(*disc));
    Wrapped(DiscDetail(*disc));
    // Offered unless the search below already found that same file.
    if (disc->kind == DriveDisc::kMountedImage && !disc->backing_file.empty() &&
        model_.Found() != std::optional<fs::path>(disc->backing_file)) {
      ImGui::TextDisabled("%s", std::format("It's {}", PathToUtf8(disc->backing_file)).c_str());
      if (BigButton("Use this file##mounted")) model_.PickSource(disc->backing_file);
    }
    ImGui::Spacing();
  }
  if (model_.Found()) {
    Good(std::format("We found your game: {}", FileName(*model_.Found())));
    ImGui::TextDisabled("in your %s folder", FileName(model_.Found()->parent_path()).c_str());
    if (BigButton("Use this file")) model_.UseFound();
    ImGui::Spacing();
    Wrapped("Not the right one?");
  } else if (model_.Searching()) {
    ImGui::TextDisabled("Looking for your game file in Downloads, Desktop and Documents...");
  }
  if (BigButton("Find my game file...")) pick_ = PickRequest::kImage;
  Wrapped("Or drag your .iso file from a File Explorer window and drop it anywhere on this window.");
  ImGui::Spacing();
  if (LinkButton("How do I get my game file?")) pick_ = PickRequest::kOpenGuide;
  if (Section("More options", welcome_more_)) {
    if (Button("My game is a folder of files...")) pick_ = PickRequest::kFolder;
    DrawPathEntry("Or type or paste where it is:", PickRequest::kImage);
  }
}

void WizardDialog::DrawChecking() {
  Heading("Checking your game file");
  Wrapped(std::format("Looking at {}...", FileName(model_.SourcePath())));
  ImGui::ProgressBar(-1.0f * static_cast<float>(ImGui::GetTime()), ImVec2(-1, 0), "");
}

void WizardDialog::DrawOptions() {
  Heading("Ready to install");
  Good(model_.SourceIsImage() ? std::format("Your game file is good: {}", FileName(model_.SourcePath()))
                              : "Your game folder is good.");
  ImGui::Spacing();
  // Worked out in the background: it looks at every game file already in the folder.
  const TargetStatus* status = model_.PeekTargetStatus();
  if (model_.Choice() == InstallChoice::kCopy) {
    if (!status) {
      ImGui::TextDisabled("Checking the space on your drive...");
    } else {
      Wrapped(std::format("It will be installed to {}", PathToUtf8(status->effective_target)));
      const SpaceCheck& space = status->space;
      if (space.known) {
        Wrapped(std::format("Needs {}. This drive has {} free.", Gb(space.needed), Gb(space.available)));
        if (!space.enough) {
          Warning("There isn't enough free space on this drive. Free some up and press \"Check again\", "
                  "or press \"Change where it goes\" and pick another drive.");
          if (Button("Check again")) model_.RecheckTarget();
        }
      }
      Warning(status->problem);
    }
  } else {
    Wrapped("We'll check every file first. Nothing is copied.");
  }
  ImGui::Spacing();
  if (BigButton(model_.Choice() == InstallChoice::kCopy ? "Install" : "Check and continue",
                status && model_.CanStartWith(*status))) {
    model_.StartInstall();
  }
  ImGui::SameLine();
  if (Button("Back")) model_.Back();
  if (model_.Choice() == InstallChoice::kCopy && Button("Change where it goes...")) pick_ = PickRequest::kTarget;

  if (Section("More options", options_more_)) {
    if (model_.SourceIsImage()) {
      if (Radio("Install (recommended)", model_.Choice() == InstallChoice::kCopy)) {
        model_.SetChoice(InstallChoice::kCopy);
      }
      if (Radio("Play straight from the .iso file (uses no extra space, but the file must stay "
                "where it is)",
                model_.Choice() == InstallChoice::kUseImage)) {
        model_.SetChoice(InstallChoice::kUseImage);
      }
    } else {
      if (Radio("Use the folder where it is (recommended)", model_.Choice() == InstallChoice::kUseFolder)) {
        model_.SetChoice(InstallChoice::kUseFolder);
      }
      if (Radio("Copy it to a new place", model_.Choice() == InstallChoice::kCopy)) {
        model_.SetChoice(InstallChoice::kCopy);
      }
    }
    if (model_.Choice() == InstallChoice::kCopy) DrawPathEntry("Or type where to install:", PickRequest::kTarget);
  }
}

void WizardDialog::DrawInstalling() {
  const InstallJob* job = model_.Job();
  if (!job) return;
  const bool copying = !model_.IsVerifying() && model_.Choice() == InstallChoice::kCopy;
  Heading(copying ? "Installing..." : "Checking your game files...");
  Wrapped(copying ? "You can leave it running. Large files on a hard disk can take a few minutes."
                  : "Every file is checked against the original disc. Large files on a hard disk can "
                    "take a few minutes.");
  // Bytes and files both count: through the thousands of small sound files, bytes alone barely
  // move and the page looked frozen.
  const uint64_t files_done = job->FilesDone(), files_total = job->FilesTotal();
  const double fraction = WorkFraction(job->BytesDone(), job->BytesTotal(), files_done, files_total);
  ImGui::SetWindowFontScale(1.4f * UiScale());
  ImGui::ProgressBar(static_cast<float>(fraction), ImVec2(-1, 40 * UiScale()),
                     std::format("{:.0f}%", fraction * 100.0).c_str());
  ImGui::SetWindowFontScale(BaseFontScale());
  ImGui::TextDisabled("%s of %s %s", FormatMegabytes(job->BytesDone()).c_str(),
                      FormatMegabytes(job->BytesTotal()).c_str(), copying ? "copied" : "checked");
  if (const std::string folder = DescribeGameFolder(job->CurrentFile()); !folder.empty()) {
    ImGui::TextDisabled("%s %s: file %s of %s", copying ? "Copying" : "Checking", folder.c_str(),
                        FormatCount(std::min(files_done + 1, files_total)).c_str(), FormatCount(files_total).c_str());
  } else {
    ImGui::TextDisabled("File %s of %s", FormatCount(std::min(files_done + 1, files_total)).c_str(),
                        FormatCount(files_total).c_str());
  }
  const std::string left = install_eta_.Update(model_.JobSerial(), fraction);
  Wrapped(left.empty() ? std::string("Working out how long this will take...") : left);
  ImGui::Spacing();
  if (!confirm_cancel_) {
    if (Button("Cancel")) confirm_cancel_ = true;
  } else {
    Wrapped("Stop now? What's been copied so far is kept, so you can carry on later.");
    if (Button("Stop")) {
      model_.Cancel();
      confirm_cancel_ = false;
    }
    ImGui::SameLine();
    if (Button("Keep going")) confirm_cancel_ = false;
  }
}

void WizardDialog::DrawProblems() {
  Heading("Some of the game files are damaged");
  const InstallReport& report = model_.Report();
  Wrapped("A few files in your copy don't match the original disc. The game might still work, but "
          "it could crash or look wrong in places. Making a new copy of your disc usually fixes "
          "this.");
  if (Section("Show which files", show_files_)) {
    FileList("Different", report.mismatched);
    FileList("Missing", report.missing);
  }
  ImGui::Spacing();
  if (BigButton("Try again")) model_.Resume();
  ImGui::SameLine();
  if (Button("Install anyway")) model_.AcceptProblems();
  ImGui::SameLine();
  if (Button("Back")) model_.Back();
}

void WizardDialog::DrawFailed() {
  Heading("Installing stopped");
  Warning(model_.Report().error);
  Wrapped("What's been copied so far is kept. \"Try again\" carries on from where it stopped.");
  ImGui::Spacing();
  if (BigButton("Try again")) model_.Resume();
  ImGui::SameLine();
  if (Button("Back")) model_.Back();
}

void WizardDialog::DrawCancelled() {
  if (model_.IsVerifying()) {
    Heading("Checking is paused");
    Wrapped("Your game is still installed; nothing was changed.");
    if (BigButton("Carry on checking")) model_.Resume();
    ImGui::SameLine();
    if (Button("Back to the game")) model_.BackToGame();
    return;
  }
  Heading("Installing is paused");
  Wrapped("What's been copied so far is kept.");
  if (model_.ConfirmingStartOver()) {
    if (model_.RepairingExisting()) {
      Warning("Start the repair again from the beginning? Your installed game stays where it is; its "
              "files are replaced one by one as they're copied again.");
      if (DangerButton("Yes, start again")) model_.StartOver();
    } else {
      Warning("Delete everything copied so far and start again from the beginning?");
      if (DangerButton("Yes, delete and start over")) model_.StartOver();
    }
    ImGui::SameLine();
    if (BigButton("No, keep it")) model_.CancelStartOver();
    return;
  }
  if (BigButton("Carry on")) model_.Resume();
  ImGui::SameLine();
  if (Button("Start over")) model_.RequestStartOver();
  ImGui::SameLine();
  if (Button("Quit")) quit_ = true;
}

void WizardDialog::DrawResume() {
  Heading("Finish installing?");
  Wrapped(std::format("Last time, installing from {} didn't finish.", FileName(model_.SourcePath())));
  if (model_.ConfirmingStartOver()) {
    if (model_.RepairingExisting()) {
      Warning("Start the repair again from the beginning? Your installed game stays where it is; its "
              "files are replaced one by one as they're copied again.");
      if (DangerButton("Yes, start again")) model_.StartOver();
    } else {
      Warning("Delete everything copied so far and start again from the beginning?");
      if (DangerButton("Yes, delete and start over")) model_.StartOver();
    }
    ImGui::SameLine();
    if (BigButton("No, keep it")) model_.CancelStartOver();
    return;
  }
  if (BigButton("Carry on")) model_.Resume();
  ImGui::SameLine();
  if (Button("Start over")) model_.RequestStartOver();
  ImGui::SameLine();
  if (Button("Use a different file")) model_.Back();
}

void WizardDialog::DrawPreparingShaders() {
  const ShaderPrepJob* job = model_.ShaderPrep();
  Heading("Preparing the graphics");
  Wrapped("Getting the game's shaders ready, so nothing pops in later.");
  const uint64_t total = job ? job->StepsTotal() : 0;
  const float fraction = total ? static_cast<float>(double(job->StepsDone()) / double(total)) : 0.0f;
  ImGui::SetWindowFontScale(1.4f * UiScale());
  if (total) {
    ImGui::ProgressBar(fraction, ImVec2(-1, 40 * UiScale()), std::format("{:.0f}%", fraction * 100.0f).c_str());
  } else {
    ImGui::ProgressBar(-1.0f * static_cast<float>(ImGui::GetTime()), ImVec2(-1, 40 * UiScale()), "");
  }
  ImGui::SetWindowFontScale(BaseFontScale());
  if (total) {
    if (const std::string left = shader_eta_.Update(model_.ShaderPrepSerial(), fraction); !left.empty()) ImGui::TextDisabled("%s", left.c_str());
  }
  // It has no Cancel because it's short; if it stalls (a slow or unplugged drive), Skip appears.
  // Quit is always there (QuitPlacementFor).
  const auto now = std::chrono::steady_clock::now();
  if (model_.CanSkipShaderPrep(now)) {
    ImGui::Spacing();
    Wrapped("This is taking longer than it should. You can skip it: the game then prepares the graphics "
            "while you play, and tries again next time.");
    if (Button("Skip")) model_.SkipShaderPrep(now);
  }
  if (QuitPlacementFor(model_.Page()) == QuitPlacement::kPageButton) {
    ImGui::Spacing();
    if (Button("Quit")) quit_ = true;
  }
}

void WizardDialog::DrawDone() {
  const InstallReport& report = model_.Report();
  Heading(model_.IsVerifying() ? "Your game files are fine" : "All set!");
  if (report.override_accepted) {
    Warning("Installed, but some files were damaged. If the game misbehaves, make a new copy of "
            "your disc and install again.");
  } else {
    Good(model_.IsVerifying() ? "Every file checked out." : "The game is installed and every file checked out.");
  }
  if (!model_.ShaderPrepSummary().empty()) ImGui::TextDisabled("%s", model_.ShaderPrepSummary().c_str());
  ImGui::Spacing();
  if (model_.UpdatesByRecompLauncher()) {
    ImGui::TextDisabled("Recomp Launcher keeps the game up to date.");
  } else {
    bool updates = model_.CheckForUpdates();
    const bool toggled =
        ImGui::Checkbox("Check for updates when the game starts (recommended)", &updates);
    if (toggled) {
      model_.SetCheckForUpdates(updates);
    } else if (Clicked(false)) {
      model_.SetCheckForUpdates(!updates);
    }
  }
  DrawDeleteIso();
  const WizardModel::IsoDeleteState iso = model_.IsoState();
  if (iso == WizardModel::IsoDeleteState::kWorking || iso == WizardModel::IsoDeleteState::kAskPermanent) return;
  ImGui::Spacing();
  if (BigButton("Play")) finish_error_ = model_.Finish();
  Warning(finish_error_);
}

void WizardDialog::DrawDeleteIso() {
  using State = WizardModel::IsoDeleteState;
#ifndef _WIN32
  // Only Windows' Recycle Bin is wired up; elsewhere every delete would be a permanent one,
  // explained in Windows' terms. The playtest is Windows only, so it isn't offered.
  return;
#endif
  const std::optional<WizardModel::IsoOffer> offer = model_.DeleteIsoOffer();
  if (!offer) return;
  switch (model_.IsoState()) {
    case State::kNone: {
      // Unticked until the player ticks it. A missed click only counts the strict way, as for a
      // destructive button.
      bool remove = model_.DeleteIso();
      // A checkbox label doesn't wrap, so the details go underneath it.
      const bool toggled = ImGui::Checkbox("Delete my game file to free up space", &remove);
      if (toggled) {
        model_.SetDeleteIso(remove);
      } else if (Clicked(false, true)) {
        model_.SetDeleteIso(!remove);
      }
      ImGui::Indent(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
      ImGui::TextDisabled("%s", std::format("{}, {}. You'll need it again if you ever reinstall or repair the game.",
                                            offer->name, FormatGigabytes(offer->size))
                                    .c_str());
      if (model_.DeleteIso()) ImGui::TextDisabled("It goes to the Recycle Bin when you press Play.");
      ImGui::Unindent(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x);
      break;
    }
    case State::kWorking:
      ImGui::Spacing();
      Wrapped(std::format("Making sure the game is saved to the disk, then moving {} to the Recycle Bin...",
                          offer->name));
      break;
    case State::kAskPermanent:
      ImGui::Spacing();
      Warning(std::format("{} can't go to the Recycle Bin: it's too big for it, or it's on a USB or "
                          "network drive. Delete it for good instead? This can't be undone.",
                          offer->name));
      ImGui::Spacing();
      if (BigButton("Keep it")) model_.AnswerPermanentDelete(false);
      ImGui::SameLine();
      if (DangerButton("Delete it for good")) model_.AnswerPermanentDelete(true);
      break;
    case State::kFailed:
      ImGui::Spacing();
      Warning(model_.IsoMessage());
      break;
  }
}

}  // namespace eatlead::launcher
