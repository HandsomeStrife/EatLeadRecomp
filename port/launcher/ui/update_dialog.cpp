// eatlead launcher - update prompts

#include "update_dialog.h"

#include "eatlead_strings.h"
#include "launcher.h"

#include <format>

#include <imgui.h>

namespace eatlead::launcher {

void UpdateDialog::ShowOffer(std::string version, std::string notes, bool can_install_in_place) {
  std::lock_guard lock(mutex_);
  mode_ = Mode::kOffer;
  version_ = std::move(version);
  notes_ = std::move(notes);
  in_place_ = can_install_in_place;
}

void UpdateDialog::ShowRollbackOffer(std::string from, std::string to) {
  std::lock_guard lock(mutex_);
  mode_ = Mode::kRollbackOffer;
  from_ = std::move(from);
  version_ = std::move(to);
}

void UpdateDialog::ShowNotice(std::string heading, std::string body) {
  std::lock_guard lock(mutex_);
  mode_ = Mode::kNotice;
  heading_ = std::move(heading);
  body_ = std::move(body);
}

void UpdateDialog::ShowWorking(std::string status, uint64_t done, uint64_t total) {
  std::lock_guard lock(mutex_);
  mode_ = Mode::kWorking;
  status_ = std::move(status);
  done_ = done;
  total_ = total;
}

void UpdateDialog::ShowFailed(std::string error) {
  std::lock_guard lock(mutex_);
  mode_ = Mode::kFailed;
  error_ = std::move(error);
}

UpdateDialog::Choice UpdateDialog::TakeChoice() {
  std::lock_guard lock(mutex_);
  return std::exchange(choice_, Choice::kNone);
}

void UpdateDialog::Close() {
  std::lock_guard lock(mutex_);
  closed_ = true;
}

bool UpdateDialog::Draw(ImGuiIO& io) {
  std::lock_guard lock(mutex_);
  BeginLatchedFrame(io);
  if (closed_) return false;
  BeginPanel(io, "##eatlead_update");
  switch (mode_) {
    case Mode::kOffer:
      Heading(std::format("Version {} is available", version_).c_str());
      ImGui::Text("You have version %s.", EATLEAD_VERSION);
      if (!notes_.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("What's new");
        ImGui::BeginChild("##notes", ImVec2(0, 220 * UiScale()), ImGuiChildFlags_Borders);
        ImGui::TextWrapped("%s", notes_.c_str());
        ImGui::EndChild();
      }
      Wrapped(in_place_ ? "Updating downloads the new version, then restarts the game. Your saves, "
                          "settings and game files are not touched."
                        : "This copy is installed somewhere the game can't write to, so the download "
                          "page will open instead.");
      ImGui::Spacing();
      if (Button(in_place_ ? "Update" : "Open the download page")) choice_ = Choice::kUpdate;
      ImGui::SameLine();
      if (Button("Later")) choice_ = Choice::kLater;
      ImGui::SameLine();
      if (Button("Skip this version")) choice_ = Choice::kSkip;
      break;
    case Mode::kWorking: {
      Heading("Updating");
      const float fraction = total_ ? static_cast<float>(double(done_) / double(total_)) : -1.0f *
                                          static_cast<float>(ImGui::GetTime());
      ImGui::ProgressBar(fraction, ImVec2(-1, 28 * UiScale()), total_ ? std::format("{:.0f}%", fraction * 100).c_str() : "");
      Wrapped(status_);
      if (total_) {
        ImGui::TextDisabled("%s of %s", FormatMegabytes(done_).c_str(), FormatMegabytes(total_).c_str());
        if (const std::string left = eta_.Update(1, fraction); !left.empty()) ImGui::TextDisabled("%s", left.c_str());
      }
      break;
    }
    case Mode::kFailed:
      Heading("The update didn't work");
      Warning(error_);
      Wrapped("Nothing was changed. The game will start with your current version.");
      if (Button("Continue")) choice_ = Choice::kOk;
      break;
    case Mode::kRollbackOffer:
      Heading(std::format("Version {} didn't start properly", version_).c_str());
      Wrapped(std::format("It failed to start more than once since it was installed. You can go back to "
                          "version {}, which you were using before. Saves and settings are kept either way.",
                          from_));
      // Older versions know nothing of save slots: they play user\, Save 1.
      if (ConfiguredSaveSlot() > 1) Warning(std::string(Tr(Lang::kEnglish, "slots.rollback_note")));
      if (Button(std::format("Go back to {}", from_).c_str())) choice_ = Choice::kRollback;
      ImGui::SameLine();
      if (Button(std::format("Keep {}", version_).c_str())) choice_ = Choice::kKeep;
      break;
    case Mode::kNotice:
      Heading(heading_.c_str());
      Wrapped(body_);
      if (Button("OK")) choice_ = Choice::kOk;
      break;
  }
  EndPanel();
  return true;
}

}  // namespace eatlead::launcher
