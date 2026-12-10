// eatlead launcher - update prompts shown before the title starts

#pragma once

#include <atomic>
#include <mutex>
#include <string>

#include "core/progress_estimate.h"
#include "latched_dialog.h"

namespace eatlead::launcher {

class UpdateDialog final : public LatchedDialog {
 public:
  enum class Mode {
    kOffer,          ///< A new version: What's new, Update now, Later, Skip this version.
    kWorking,        ///< Downloading, checking and installing.
    kFailed,         ///< The update didn't happen; Continue starts the current version.
    kRollbackOffer,  ///< The new version failed to start twice: go back?
    kNotice,         ///< A one-button message.
  };
  enum class Choice { kNone, kUpdate, kLater, kSkip, kRollback, kKeep, kOk };

  bool Draw(ImGuiIO& io) override;

  // All of these may be called from any thread.
  void ShowOffer(std::string version, std::string notes, bool can_install_in_place);
  void ShowRollbackOffer(std::string from, std::string to);
  void ShowNotice(std::string heading, std::string body);
  void ShowWorking(std::string status, uint64_t done, uint64_t total);
  void ShowFailed(std::string error);
  /** The player's answer, once; kNone until then. */
  Choice TakeChoice();
  /** Asks the dialog to close itself on its next Draw; Gone() turns true once the UI dropped it. */
  void Close();
  bool Gone() const { return gone_.load(); }
  void OnClose() override { gone_ = true; }

 private:
  std::mutex mutex_;
  Mode mode_ = Mode::kNotice;
  Choice choice_ = Choice::kNone;
  std::string heading_, body_, version_, from_, notes_, status_, error_;
  bool in_place_ = true;
  uint64_t done_ = 0, total_ = 0;
  TimeLeftClock eta_;
  bool closed_ = false;
  std::atomic<bool> gone_{false};
};

}  // namespace eatlead::launcher
