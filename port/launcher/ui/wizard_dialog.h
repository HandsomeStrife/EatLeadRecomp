// eatlead launcher - the install wizard, drawn with ImGui over the game window
//
// Written for players who have never set up a PC game by hand: big buttons, plain words, the game
// file found automatically when it can be, and drag-and-drop.

#pragma once

#include <array>
#include <mutex>
#include <optional>
#include <string>

#include "core/progress_estimate.h"
#include "core/pick_wait.h"
#include "core/wizard_model.h"
#include "latched_dialog.h"

namespace eatlead::launcher {

class WizardDialog final : public LatchedDialog {
 public:
  explicit WizardDialog(WizardModel& model) : model_(model) {}

  bool Draw(ImGuiIO& io) override;
  void OnUIEvent(const rex::ui::UIEvent& event) override;

  /** Hands a request to the UI thread, clearing it. */
  PickRequest TakePickRequest();
  /** The link for kOpenLink. */
  std::string TakeLink();
  /**
   * A native picker for `request` is opening. Until ApplyPick, the pages are drawn disabled, under a
   * notice whose buttons bring the picker forward or stop waiting for it (see PickWait).
   */
  void BeginPick(PickRequest request);
  /** Each frame of the wait: whether the picker has a window. False once the wait has ended. */
  bool ObservePicker(bool picker_window);
  /**
   * Applies what the native picker returned (empty when cancelled), unless the wizard has moved on
   * since BeginPick: then the result is dropped. Returns whether it was applied.
   */
  bool ApplyPick(PickRequest request, const fs::path& path);
  /** The notice's "Show it", and "Close it" when there is a picker window to close; cleared as taken. */
  bool TakeShowPicker();
  bool TakeClosePicker();
  /** Shows the result of writing a problem report. */
  void SetReportResult(std::string message);
  /** Locks the model against Draw. */
  std::unique_lock<std::mutex> Lock() { return std::unique_lock(mutex_); }
  /** True once the player closed the wizard without finishing. */
  bool Quit() const { return quit_; }

  static constexpr const char* kDumpingGuide =
      "https://github.com/HandsomeStrife/EatLeadRecomp/blob/main/PLAYTEST.md#2-get-your-game-file";

 private:
  void DrawPreflight();
  void DrawWelcome();
  void DrawChecking();
  void DrawOptions();
  void DrawInstalling();
  void DrawProblems();
  void DrawFailed();
  void DrawCancelled();
  void DrawResume();
  void DrawPreparingShaders();
  void DrawDone();
  void DrawDeleteIso();
  void DrawFooter();
  void DrawPickerNotice();
  void DrawPathEntry(const char* label, PickRequest kind);
  bool BigButton(const char* label, bool enabled = true);
  bool LinkButton(const char* label);

  WizardModel& model_;
  std::mutex mutex_;
  PickRequest pick_ = PickRequest::kNone;
  std::string link_;
  std::optional<fs::path> dropped_;
  std::string report_result_;
  std::array<char, 1024> typed_path_{};
  bool confirm_cancel_ = false;
  std::string finish_error_;
  bool quit_ = false;
  PickWait pick_wait_;
  bool picker_window_ = false;
  bool show_picker_ = false;
  bool close_picker_window_ = false;
  bool text_focused_ = false;
  bool welcome_more_ = false;
  bool options_more_ = false;
  bool show_files_ = false;
  std::optional<WizardPage> logged_page_;
  bool logged_found_ = false;
  fs::path logged_disc_;
  TimeLeftClock install_eta_;
  TimeLeftClock shader_eta_;
};

}  // namespace eatlead::launcher
