// eatlead launcher - "Your save looks damaged"

#include "damage_notice_dialog.h"

#include <format>
#include <utility>

#include <imgui.h>

namespace eatlead::launcher {

DamageNoticeDialog::DamageNoticeDialog(fs::path copy, fs::path slot_folder, Lang lang)
    : copy_(std::move(copy)), slot_folder_(std::move(slot_folder)), lang_(lang) {
  SuppressLatchedClicks();
}

void DamageNoticeDialog::PadInput(uint16_t presses) {
  if (!Armed()) return;
  std::lock_guard lock(mutex_);
  if (presses & kPadA) dismissed_ = true;
  if (presses & kPadX) open_requested_ = true;
}

bool DamageNoticeDialog::Dismissed() {
  std::lock_guard lock(mutex_);
  return dismissed_;
}

bool DamageNoticeDialog::TakeOpenRequest() {
  std::lock_guard lock(mutex_);
  return std::exchange(open_requested_, false);
}

void DamageNoticeDialog::SetOpenFailed() {
  std::lock_guard lock(mutex_);
  open_failed_ = true;
}

bool DamageNoticeDialog::Draw(ImGuiIO& io) {
  std::lock_guard lock(mutex_);
  BeginLatchedFrame(io);
  if (dismissed_) return false;
  const bool armed = Armed();
  BeginPanel(io, "##eatlead_damage_notice");
  Heading(T("slots.damage_title").c_str());
  Wrapped(T("slots.damage_body"));
  ImGui::Spacing();
  ImGui::Indent();
  Wrapped(PathToUtf8(copy_));
  ImGui::Unindent();
  ImGui::Spacing();
  Wrapped(Fill(Tr(lang_, "slots.damage_restore"), "folder", PathToUtf8(slot_folder_)));
  if (open_failed_) {
    ImGui::Spacing();
    Warning(T("slots.open_failed"));
  }
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  if (Button(T("slots.ok").c_str(), armed)) dismissed_ = true;
  ImGui::SameLine();
  if (Button(T("slots.open_folder").c_str(), armed)) open_requested_ = true;
  if (armed && EnterThisFrame()) dismissed_ = true;
  ImGui::Spacing();
  ImGui::TextDisabled("%s", std::format("{}:  A {}  ·  X {}", T("slots.controller"), T("slots.ok"),
                                        T("slots.open_folder"))
                                .c_str());
  ImGui::TextDisabled("%s", std::format("{}:  {} {}", T("slots.keyboard"), Tr(lang_, "key.Return"), T("slots.ok")).c_str());
  EndPanel();
  return true;
}

}  // namespace eatlead::launcher
