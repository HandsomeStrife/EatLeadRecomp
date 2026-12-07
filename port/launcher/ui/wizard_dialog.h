// eatlead launcher - the install wizard, drawn with ImGui over the game window

#pragma once

#include <array>
#include <atomic>
#include <mutex>
#include <optional>
#include <string>


#include "core/wizard_model.h"
#include "latched_dialog.h"

namespace eatlead::launcher {

/** A native picker the dialog wants; shown by the UI thread between frames. */
enum class PickRequest { kNone, kImage, kFolder, kTarget, kOpenGuide };

class WizardDialog final : public LatchedDialog {
 public:
  explicit WizardDialog(WizardModel& model) : model_(model) {}

  bool Draw(ImGuiIO& io) override;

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

  WizardModel& model_;
  std::mutex mutex_;
  PickRequest pick_ = PickRequest::kNone;
  std::array<char, 1024> typed_path_{};
  bool confirm_cancel_ = false;
  std::string finish_error_;
  bool quit_ = false;
  bool text_focused_ = false;
};

}  // namespace eatlead::launcher
