// eatlead launcher - waiting for a native file picker

#include "pick_wait.h"

#include <utility>

namespace eatlead::launcher {

void PickWait::Begin(PickRequest request, WizardModel::PickToken token, Clock::time_point now) {
  open_ = Open{request, token, now};
  no_window_help_ = false;
}

void PickWait::Observe(bool picker_window, Clock::time_point now) {
  if (!open_) return;
  if (picker_window) {
    no_window_help_ = false;
  } else if (now - open_->started >= kNoWindowGrace) {
    no_window_help_ = true;
  }
}

bool PickWait::Close(bool picker_window) {
  open_.reset();
  return picker_window;
}

std::optional<WizardModel::PickToken> PickWait::Finish(PickRequest request) {
  const std::optional<Open> open = std::exchange(open_, std::nullopt);
  if (!open || open->request != request) return std::nullopt;
  return open->token;
}

}  // namespace eatlead::launcher
