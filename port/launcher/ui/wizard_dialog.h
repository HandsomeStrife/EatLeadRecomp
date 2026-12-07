// eatlead launcher - the install wizard, drawn with ImGui over the game window

#pragma once

#include <array>
#include <atomic>
#include <mutex>
#include <optional>
#include <string>

#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>

#include "core/wizard_model.h"

namespace eatlead::launcher {

/** A native picker the dialog wants; shown by the UI thread between frames. */
enum class PickRequest { kNone, kImage, kFolder, kTarget, kOpenGuide };

/**
 * With no title running, the SDK repaints the UI about ten times a second, and it hands mouse
 * buttons to ImGui as state rather than queued events. A click shorter than a frame would be lost.
 * The dialog also listens to raw input: a release with no frame having seen the button held becomes
 * a click on whatever is under the pointer on the next frame. Clicks ImGui did see are never
 * counted twice.
 */
class WizardDialog final : public rex::ui::DialogBase, public rex::ui::IUIEventListener {
 public:
  explicit WizardDialog(WizardModel& model) : model_(model) {}

  bool Draw(ImGuiIO& io) override;
  bool WantsExclusiveInput() const override { return true; }

  void OnUIEvent(const rex::ui::UIEvent&) override {}
  void OnInputEvent(rex::InputEvent& event) override;

  /** Hands a pick request to the UI thread, clearing it. */
  PickRequest TakePickRequest();
  /** Applies what the native picker returned (empty when cancelled). */
  void ApplyPick(PickRequest request, const fs::path& path);
  /** Locks the model against Draw, which runs on the present thread. */
  std::unique_lock<std::mutex> Lock() { return std::unique_lock(mutex_); }
  /** True once the player closed the wizard without finishing. */
  bool Quit() const { return quit_; }

  static constexpr const char* kDumpingGuide =
      "https://github.com/HandsomeStrife/EatLeadRecomp/blob/main/docs/dumping.md";

 private:
  void DrawWelcome();
  void DrawChecking();
  void DrawOptions();
  void DrawInstalling();
  void DrawProblems();
  void DrawFailed();
  void DrawCancelled();
  void DrawResume();
  void DrawDone();
  void DrawPathEntry(const char* label, PickRequest kind);
  /** True when the last item was clicked, by ImGui or by a click it missed. */
  bool Clicked(bool imgui_clicked);
  bool Button(const char* label, bool enabled = true);
  bool Radio(const char* label, bool active);

  WizardModel& model_;
  std::mutex mutex_;
  PickRequest pick_ = PickRequest::kNone;
  std::array<char, 1024> typed_path_{};
  bool confirm_cancel_ = false;
  std::string finish_error_;
  bool quit_ = false;

  std::atomic<bool> saw_down_{false};
  std::atomic<bool> missed_click_{false};
  bool click_this_frame_ = false;
  std::atomic<bool> enter_released_{false};
  bool enter_this_frame_ = false;
  bool text_focused_ = false;
};

}  // namespace eatlead::launcher
