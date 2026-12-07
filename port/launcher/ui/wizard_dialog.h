// eatlead launcher - the install wizard, drawn with ImGui over the game window
//
// Written for players who have never set up a PC game by hand: big buttons, plain words, the game
// file found automatically when it can be, and drag-and-drop.

#pragma once

#include <array>
#include <mutex>
#include <optional>
#include <string>

#include "core/wizard_model.h"
#include "latched_dialog.h"

namespace eatlead::launcher {

/** Work the dialog hands to the UI thread between frames. */
enum class PickRequest { kNone, kImage, kFolder, kTarget, kOpenGuide, kOpenLink, kReport };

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
   * A native picker for `request` is opening. Until ApplyPick, the wizard is drawn disabled, with a
   * notice whose buttons ask to bring the picker forward or close it.
   */
  void BeginPick(PickRequest request);
  /**
   * Applies what the native picker returned (empty when cancelled), unless the wizard has moved on
   * since BeginPick: then the result is dropped. Returns whether it was applied.
   */
  bool ApplyPick(PickRequest request, const fs::path& path);
  /** The notice's "Show it" and "Close it", cleared as they are taken. */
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
  void DrawDone();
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
  struct OpenPick {
    PickRequest request;
    WizardModel::PickToken token;
  };
  std::optional<OpenPick> open_pick_;
  bool show_picker_ = false;
  bool close_picker_ = false;
  bool text_focused_ = false;
  bool welcome_more_ = false;
  bool options_more_ = false;
  bool show_files_ = false;
  std::optional<WizardPage> logged_page_;
  bool logged_found_ = false;
};

}  // namespace eatlead::launcher
