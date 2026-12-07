// eatlead launcher - install wizard dialog

#include "wizard_dialog.h"

#include <algorithm>
#include <format>

#include <imgui.h>
#include <imgui_internal.h>

namespace eatlead::launcher {

namespace {

constexpr float kPanelWidth = 760.0f;

std::string Gb(uint64_t bytes) { return std::format("{:.1f} GB", bytes / 1e9); }

void Heading(const char* text) {
  ImGui::SetWindowFontScale(1.6f);
  ImGui::TextUnformatted(text);
  ImGui::SetWindowFontScale(1.15f);
  ImGui::Separator();
  ImGui::Spacing();
}

void Wrapped(const std::string& text) {
  if (!text.empty()) ImGui::TextWrapped("%s", text.c_str());
}

void Warning(const std::string& text) {
  if (text.empty()) return;
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.72f, 0.3f, 1.0f));
  ImGui::TextWrapped("%s", text.c_str());
  ImGui::PopStyleColor();
}

void FileList(const char* title, const std::vector<std::string>& files) {
  if (files.empty()) return;
  ImGui::Text("%s (%zu):", title, files.size());
  ImGui::BeginChild(title, ImVec2(0, 110), ImGuiChildFlags_Borders);
  for (const std::string& file : files) ImGui::TextUnformatted(file.c_str());
  ImGui::EndChild();
}

}  // namespace

void WizardDialog::OnInputEvent(rex::InputEvent& event) {
  // While the pointer is over the dialog the SDK holds back button-down from listeners, but
  // button-up always arrives. If no frame saw the button held since the last release, ImGui
  // missed the whole click.
  if (event.type == rex::InputEvent::Type::kButtonUp && event.button == rex::MouseButton::kLeft &&
      !saw_down_.exchange(false)) {
    missed_click_ = true;
  }
  // Key-up also always arrives; Enter submits a typed path (its down/up pair can land in one frame).
  if (event.type == rex::InputEvent::Type::kKeyUp && event.key == rex::VirtualKey::kReturn) {
    enter_released_ = true;
  }
}

bool WizardDialog::Clicked(bool imgui_clicked) {
  if (imgui_clicked) return true;
  if (click_this_frame_ && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
    click_this_frame_ = false;
    return true;
  }
  return false;
}

bool WizardDialog::Button(const char* label, bool enabled) {
  ImGui::BeginDisabled(!enabled);
  const bool pressed = Clicked(ImGui::Button(label, ImVec2(0, 34))) && enabled;
  ImGui::EndDisabled();
  return pressed;
}

bool WizardDialog::Radio(const char* label, bool active) {
  return Clicked(ImGui::RadioButton(label, active));
}

PickRequest WizardDialog::TakePickRequest() {
  std::lock_guard lock(mutex_);
  return std::exchange(pick_, PickRequest::kNone);
}

void WizardDialog::ApplyPick(PickRequest request, const fs::path& path) {
  std::lock_guard lock(mutex_);
  if (path.empty()) return;
  switch (request) {
    case PickRequest::kImage:
    case PickRequest::kFolder:
      model_.PickSource(path);
      break;
    case PickRequest::kTarget:
      model_.SetTargetChoice(path);
      break;
    case PickRequest::kOpenGuide:
    case PickRequest::kNone:
      break;
  }
}

bool WizardDialog::Draw(ImGuiIO& io) {
  std::lock_guard lock(mutex_);
  if (io.MouseDown[0]) saw_down_ = true;
  // At ten frames a second, ImGui's default of one queued key per frame makes typing crawl.
  io.ConfigInputTrickleEventQueue = false;
  click_this_frame_ = missed_click_.exchange(false);
  enter_this_frame_ = enter_released_.exchange(false);
  model_.Tick();
  if (model_.Finished() || quit_) return false;

  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(io.DisplaySize);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.07f, 0.07f, 0.08f, 1.0f));
  ImGui::Begin("##eatlead_wizard", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
  const float width = std::min(kPanelWidth, io.DisplaySize.x - 32.0f);
  ImGui::SetCursorPos(ImVec2((io.DisplaySize.x - width) * 0.5f, std::max(24.0f, io.DisplaySize.y * 0.08f)));
  ImGui::BeginChild("##panel", ImVec2(width, 0), ImGuiChildFlags_AutoResizeY);
  ImGui::SetWindowFontScale(1.15f);
  ImGui::PushTextWrapPos(0.0f);

  switch (model_.Page()) {
    case WizardPage::kWelcome: DrawWelcome(); break;
    case WizardPage::kChecking: DrawChecking(); break;
    case WizardPage::kOptions: DrawOptions(); break;
    case WizardPage::kInstalling: DrawInstalling(); break;
    case WizardPage::kProblems: DrawProblems(); break;
    case WizardPage::kFailed: DrawFailed(); break;
    case WizardPage::kCancelled: DrawCancelled(); break;
    case WizardPage::kResume: DrawResume(); break;
    case WizardPage::kDone: DrawDone(); break;
  }

  ImGui::PopTextWrapPos();
  ImGui::EndChild();
  ImGui::End();
  ImGui::PopStyleColor();
  return !model_.Finished() && !quit_;
}

void WizardDialog::DrawPathEntry(const char* label, PickRequest kind) {
  ImGui::TextDisabled("%s", label);
  ImGui::SetNextItemWidth(-120.0f);
  const bool focused_before = text_focused_;
  ImGui::PushID(static_cast<int>(kind));
  bool entered = ImGui::InputText("##typed_path", typed_path_.data(), typed_path_.size(),
                                  ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::PopID();
  text_focused_ = ImGui::IsItemActive();
  entered = entered || (enter_this_frame_ && (focused_before || text_focused_));
  if (Clicked(false)) ImGui::SetKeyboardFocusHere(-1);
  ImGui::SameLine();
  if ((Clicked(ImGui::Button("Use path", ImVec2(110, 0))) || entered) && typed_path_[0]) {
    const fs::path path = PathFromUtf8(typed_path_.data());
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

void WizardDialog::DrawWelcome() {
  Heading("Eat Lead: The Return of Matt Hazard");
  Wrapped("This port needs the files from your own Xbox 360 disc of the game. Choose a disc "
          "image (.iso) or a folder with the extracted files. They're checked against the known "
          "good copy, then installed.");
  ImGui::Spacing();
  if (!model_.NoticeHeadline().empty()) {
    Warning(model_.NoticeHeadline());
    Wrapped(model_.NoticeDetail());
    ImGui::Spacing();
  }
  if (Button("Choose ISO file...")) pick_ = PickRequest::kImage;
  ImGui::SameLine();
  if (Button("Choose extracted folder...")) pick_ = PickRequest::kFolder;
  ImGui::SameLine();
  if (Button("How do I get these files?")) pick_ = PickRequest::kOpenGuide;
  ImGui::Spacing();
  DrawPathEntry("Or type or paste a path:", PickRequest::kImage);
  ImGui::Spacing();
  ImGui::Separator();
  if (Button("Quit")) quit_ = true;
  ImGui::SameLine();
  ImGui::TextDisabled("The dumping guide: %s", kDumpingGuide);
}

void WizardDialog::DrawChecking() {
  Heading("Checking your files");
  Wrapped(std::format("Looking at {} ...", PathToUtf8(model_.SourcePath())));
  ImGui::ProgressBar(-1.0f * static_cast<float>(ImGui::GetTime()), ImVec2(-1, 0), "");
}

void WizardDialog::DrawOptions() {
  Heading("Ready to install");
  Wrapped(std::format("{} found in {}. Its game executable matches the supported version.",
                      model_.Manifest().Name(), PathToUtf8(model_.SourcePath())));
  ImGui::Spacing();

  if (model_.SourceIsImage()) {
    if (Radio("Install (copy the game files out of the disc image)",
                           model_.Choice() == InstallChoice::kCopy)) {
      model_.SetChoice(InstallChoice::kCopy);
    }
    if (Radio("Play directly from the disc image (advanced: no copy, the .iso must "
                           "stay where it is)",
                           model_.Choice() == InstallChoice::kUseImage)) {
      model_.SetChoice(InstallChoice::kUseImage);
    }
  } else {
    if (Radio("Use this folder where it is (no copy)",
                           model_.Choice() == InstallChoice::kUseFolder)) {
      model_.SetChoice(InstallChoice::kUseFolder);
    }
    if (Radio("Copy it into an install folder",
                           model_.Choice() == InstallChoice::kCopy)) {
      model_.SetChoice(InstallChoice::kCopy);
    }
  }
  ImGui::Spacing();

  if (model_.Choice() == InstallChoice::kCopy) {
    ImGui::Text("Install to: %s", PathToUtf8(model_.EffectiveTarget()).c_str());
    if (Button("Change...")) pick_ = PickRequest::kTarget;
    DrawPathEntry("Or type a folder:", PickRequest::kTarget);
    const SpaceCheck space = model_.Space();
    if (space.known) {
      ImGui::Text("Space needed: %s    Free: %s", Gb(space.needed).c_str(),
                  Gb(space.available).c_str());
      if (!space.enough) Warning("There isn't enough free space there. Choose another location.");
    }
    Warning(model_.TargetProblem());
  } else {
    Wrapped("Every file is checked first, which takes about a minute. Nothing is copied.");
  }
  ImGui::Spacing();
  ImGui::Separator();
  if (Button("Back")) model_.Back();
  ImGui::SameLine();
  if (Button(model_.Choice() == InstallChoice::kCopy ? "Install" : "Check files",
             model_.CanStart())) {
    model_.StartInstall();
  }
}

void WizardDialog::DrawInstalling() {
  const InstallJob* job = model_.Job();
  if (!job) return;
  Heading(model_.IsVerifying() || model_.Choice() != InstallChoice::kCopy ? "Checking game files"
                                                                          : "Installing");
  const uint64_t total = std::max<uint64_t>(1, job->BytesTotal());
  const float fraction = static_cast<float>(double(job->BytesDone()) / double(total));
  ImGui::ProgressBar(fraction, ImVec2(-1, 28),
                     std::format("{:.0f}%", fraction * 100.0f).c_str());
  ImGui::Text("%llu of %llu files, %s of %s", (unsigned long long)job->FilesDone(),
              (unsigned long long)job->FilesTotal(), Gb(job->BytesDone()).c_str(),
              Gb(job->BytesTotal()).c_str());
  ImGui::TextDisabled("%s", job->CurrentFile().c_str());
  ImGui::Spacing();
  if (!confirm_cancel_) {
    if (Button("Cancel")) confirm_cancel_ = true;
  } else {
    Wrapped("Stop now? Files copied so far are kept, so you can resume later.");
    if (Button("Stop")) {
      model_.Cancel();
      confirm_cancel_ = false;
    }
    ImGui::SameLine();
    if (Button("Keep going")) confirm_cancel_ = false;
  }
}

void WizardDialog::DrawProblems() {
  Heading("Some files don't match");
  const InstallReport& report = model_.Report();
  Wrapped("These files differ from every known good copy of the disc. The game may still work, "
          "or it may crash or look wrong where they're used. A fresh dump of the disc usually "
          "fixes this.");
  FileList("Different", report.mismatched);
  FileList("Missing", report.missing);
  ImGui::Spacing();
  if (Button("Retry")) model_.Resume();
  ImGui::SameLine();
  if (Button("Install anyway (unsupported)")) model_.AcceptProblems();
  ImGui::SameLine();
  if (Button("Back")) model_.Back();
}

void WizardDialog::DrawFailed() {
  Heading("The installation stopped");
  Warning(model_.Report().error);
  Wrapped("Files copied so far are kept. Retry carries on from where it stopped.");
  ImGui::Spacing();
  if (Button("Retry")) model_.Resume();
  ImGui::SameLine();
  if (Button("Back")) model_.Back();
}

void WizardDialog::DrawCancelled() {
  Heading("Installation paused");
  Wrapped("The files copied so far are kept.");
  if (Button("Resume")) model_.Resume();
  ImGui::SameLine();
  if (Button("Start over (delete the copied files)")) model_.StartOver();
  ImGui::SameLine();
  if (Button("Quit")) quit_ = true;
}

void WizardDialog::DrawResume() {
  Heading("Finish installing?");
  Wrapped(std::format("An earlier installation from {} didn't finish.",
                      PathToUtf8(model_.SourcePath())));
  if (Button("Resume")) model_.Resume();
  ImGui::SameLine();
  if (Button("Start over")) model_.StartOver();
  ImGui::SameLine();
  if (Button("Choose different files")) model_.Back();
}

void WizardDialog::DrawDone() {
  const InstallReport& report = model_.Report();
  Heading(model_.IsVerifying() ? "Game files checked" : "Installed and verified");
  if (report.override_accepted) {
    Warning("Installed with files that don't match the known good copy (see above). If the game "
            "misbehaves, try a fresh dump.");
  } else {
    Wrapped(std::format("All {} game files match.", report.files));
  }
  ImGui::Spacing();
  bool updates = model_.CheckForUpdates();
  const bool toggled =
      ImGui::Checkbox("Check for updates when the game starts (only GitHub is contacted)", &updates);
  if (toggled) {
    model_.SetCheckForUpdates(updates);
  } else if (Clicked(false)) {
    model_.SetCheckForUpdates(!updates);
  }
  ImGui::Spacing();
  ImGui::Separator();
  if (Button("Play")) finish_error_ = model_.Finish();
  Warning(finish_error_);
}

}  // namespace eatlead::launcher
