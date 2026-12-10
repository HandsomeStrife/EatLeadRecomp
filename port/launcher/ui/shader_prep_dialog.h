// eatlead launcher - "Preparing the graphics" at startup, when an update made the shader cache stale
//
// The wizard has its own page for this; this is the same job after an update, before the title
// starts. It shows only once the job has run for a second, and offers Skip after a while, so a
// stalled read can't keep the player from the game.

#pragma once

#include <atomic>
#include <chrono>
#include <mutex>

#include "core/progress_estimate.h"
#include "core/shader_prep_job.h"
#include "latched_dialog.h"

namespace eatlead::launcher {

class ShaderPrepDialog final : public LatchedDialog {
 public:
  explicit ShaderPrepDialog(const ShaderPrepJob& job)
      : job_(job), started_(std::chrono::steady_clock::now()) {}

  bool Draw(ImGuiIO& io) override;
  /** True once, after the player pressed Skip. */
  bool TakeSkip();
  /** True once the player pressed Quit: the window fills the screen, so closing it isn't obvious. */
  bool TakeQuit();
  void Close();
  bool Gone() const { return gone_.load(); }
  void OnClose() override { gone_ = true; }

 private:
  const ShaderPrepJob& job_;
  const std::chrono::steady_clock::time_point started_;
  TimeLeftClock eta_;
  std::mutex mutex_;
  bool skip_ = false;
  bool quit_ = false;
  bool closed_ = false;
  std::atomic<bool> gone_{false};
};

}  // namespace eatlead::launcher
