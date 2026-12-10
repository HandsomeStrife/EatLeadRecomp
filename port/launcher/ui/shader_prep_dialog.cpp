// eatlead launcher - "Preparing the graphics" at startup

#include "shader_prep_dialog.h"

#include <format>

#include <imgui.h>

#include "core/wizard_model.h"

namespace eatlead::launcher {

bool ShaderPrepDialog::TakeSkip() {
  std::lock_guard lock(mutex_);
  return std::exchange(skip_, false);
}

bool ShaderPrepDialog::TakeQuit() {
  std::lock_guard lock(mutex_);
  return std::exchange(quit_, false);
}

void ShaderPrepDialog::Close() {
  std::lock_guard lock(mutex_);
  closed_ = true;
}

bool ShaderPrepDialog::Draw(ImGuiIO& io) {
  std::lock_guard lock(mutex_);
  BeginLatchedFrame(io);
  if (closed_) return false;
  BeginPanel(io, "##eatlead_shaders");
  Heading("Preparing the graphics");
  Wrapped("The game was updated, so its shaders are being prepared again.");
  const uint64_t total = job_.StepsTotal();
  const float fraction = total ? static_cast<float>(double(job_.StepsDone()) / double(total)) : 0.0f;
  ImGui::SetWindowFontScale(1.4f * UiScale());
  if (total) {
    ImGui::ProgressBar(fraction, ImVec2(-1, 40 * UiScale()), std::format("{:.0f}%", fraction * 100.0f).c_str());
  } else {
    ImGui::ProgressBar(-1.0f * static_cast<float>(ImGui::GetTime()), ImVec2(-1, 40 * UiScale()), "");
  }
  ImGui::SetWindowFontScale(BaseFontScale());
  if (total) {
    if (const std::string left = eta_.Update(&job_, fraction); !left.empty()) ImGui::TextDisabled("%s", left.c_str());
  }
  if (std::chrono::steady_clock::now() - started_ >= kShaderPrepSkipAfter) {
    ImGui::Spacing();
    Wrapped("This is taking longer than it should. You can skip it: the game then prepares the graphics "
            "while you play, and tries again next time.");
    if (Button("Skip")) skip_ = true;
  }
  ImGui::Spacing();
  ImGui::Separator();
  if (Button("Quit")) quit_ = true;
  EndPanel();
  return true;
}

}  // namespace eatlead::launcher
