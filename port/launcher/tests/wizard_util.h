// eatlead launcher tests - driving the wizard the way its dialog does

#pragma once

#include <chrono>
#include <thread>

#include "core/wizard_model.h"

namespace test {

/**
 * Presses Install and ticks until the wizard has acted on it, as the dialog's frames would: the
 * target check runs in the background, so the copy starts (or is refused) a few ticks later.
 */
inline void PressInstall(eatlead::launcher::WizardModel& wizard) {
  wizard.StartInstall();
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (wizard.InstallRequested() && std::chrono::steady_clock::now() < deadline) {
    wizard.Tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

}  // namespace test
