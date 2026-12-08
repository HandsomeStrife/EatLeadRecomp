// eatlead launcher - latched full-window dialog

#include "latched_dialog.h"

#include "core/safe_path.h"

#include <algorithm>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

namespace eatlead::launcher {

namespace {

constexpr float kPanelWidth = 760.0f;
constexpr float kBaseFontScale = 1.15f;
// The wizard is laid out for a 720-line window and grows with the window, so the text stays
// readable at 1080p and 4K (the built-in font is small).
float g_ui_scale = 1.0f;

}  // namespace

float UiScale() { return g_ui_scale; }
float BaseFontScale() { return kBaseFontScale * g_ui_scale; }

void Heading(const char* text) {
  ImGui::SetWindowFontScale(1.6f * g_ui_scale);
  ImGui::TextUnformatted(text);
  ImGui::SetWindowFontScale(BaseFontScale());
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

void LatchedDialog::OnInputEvent(rex::InputEvent& event) {
  // While the pointer is over the dialog the SDK holds back button-down from listeners, but
  // button-up always arrives. If no frame saw the button held since the last release, ImGui
  // missed the whole click.
  if (event.type == rex::InputEvent::Type::kButtonUp && event.button == rex::MouseButton::kLeft &&
      !saw_down_.exchange(false)) {
    missed_click_ = true;
  }
  // Key-up also always arrives; Enter's down/up pair can land in one frame.
  if (event.type == rex::InputEvent::Type::kKeyUp && event.key == rex::VirtualKey::kReturn) {
    enter_released_ = true;
  }
}

void LatchedDialog::BeginLatchedFrame(ImGuiIO& io) {
  if (io.MouseDown[0]) saw_down_ = true;
  // At ten frames a second, ImGui's default of one queued key per frame makes typing crawl.
  io.ConfigInputTrickleEventQueue = false;
  click_this_frame_ = missed_click_.exchange(false);
  enter_this_frame_ = enter_released_.exchange(false);
  if (suppress_frames_ > 0) {
    --suppress_frames_;
    click_this_frame_ = false;
    enter_this_frame_ = false;
  }
}

float LatchedDialog::BeginPanel(ImGuiIO& io, const char* id) {
  g_ui_scale = std::clamp(io.DisplaySize.y / 720.0f, 1.0f, 3.0f);
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(io.DisplaySize);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.07f, 0.07f, 0.08f, 1.0f));
  ImGui::Begin(id, nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
  const float width = std::min(kPanelWidth * g_ui_scale, io.DisplaySize.x - 32.0f);
  ImGui::SetCursorPos(
      ImVec2((io.DisplaySize.x - width) * 0.5f, std::max(24.0f, io.DisplaySize.y * 0.08f)));
  ImGui::BeginChild("##panel", ImVec2(width, 0), ImGuiChildFlags_AutoResizeY);
  ImGui::SetWindowFontScale(BaseFontScale());
  ImGui::PushTextWrapPos(0.0f);
  return width;
}

void LatchedDialog::EndPanel() {
  ImGui::PopTextWrapPos();
  ImGui::EndChild();
  ImGui::End();
  ImGui::PopStyleColor();
}

bool LatchedDialog::Clicked(bool imgui_clicked, bool destructive) {
  if (imgui_clicked) return true;
  if (!click_this_frame_ || input_blocked_) return false;
  const bool hovered_now = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  const bool hovered_before =
      ImGui::GetItemID() != 0 && ImGui::GetCurrentContext()->HoveredIdPreviousFrame == ImGui::GetItemID();
  if (AcceptMissedClick(hovered_now, hovered_before, destructive)) {
    click_this_frame_ = false;
    return true;
  }
  return false;
}

bool LatchedDialog::DangerButton(const char* label) {
  return Clicked(ImGui::Button(label, ImVec2(0, 34 * g_ui_scale)), true);
}

void LatchedDialog::SuppressLatchedClicks() {
  missed_click_ = false;
  enter_released_ = false;
  saw_down_ = false;
  suppress_frames_ = 2;
}

bool LatchedDialog::Button(const char* label, bool enabled) {
  ImGui::BeginDisabled(!enabled);
  const bool pressed = Clicked(ImGui::Button(label, ImVec2(0, 34 * g_ui_scale))) && enabled;
  ImGui::EndDisabled();
  return pressed;
}

bool LatchedDialog::Section(const char* label, bool& open) {
  ImGui::SetNextItemOpen(open, ImGuiCond_Always);
  const bool shown = ImGui::CollapsingHeader(label);
  if (shown != open) {
    open = shown;  // ImGui saw the click.
  } else if (Clicked(false)) {
    open = !open;  // A click ImGui missed; takes effect next frame.
  }
  return shown;
}

bool LatchedDialog::Radio(const char* label, bool active) {
  return Clicked(ImGui::RadioButton(label, active));
}

}  // namespace eatlead::launcher
