// eatlead launcher - "Your save looks damaged": shown before the game starts, after a copy of the last
// good save was kept (core/save_slots.h, KeepCopyBeforeDamage)
//
// One screen, for one-slot players too, who never see the picker. OK dismisses it for that copy; it
// never stops the game from starting. Keyboard and mouse come through ImGui, the controller through
// the launcher's loop (PadInput), as in the save picker.

#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>

#include "core/file_io.h"
#include "eatlead_strings.h"
#include "latched_dialog.h"

namespace eatlead::launcher {

class DamageNoticeDialog final : public LatchedDialog {
 public:
  /** Presses this soon after the notice opens are ignored: a press meant for the picker can't dismiss it unseen. */
  static constexpr std::chrono::milliseconds kArmDelay{600};
  static constexpr uint16_t kPadA = 0x1000, kPadX = 0x4000;

  DamageNoticeDialog(fs::path copy, fs::path slot_folder, Lang lang);

  bool WantsExclusiveInput() const override { return false; }
  bool Draw(ImGuiIO& io) override;
  void OnClose() override {}

  /** Controller buttons pressed since the last call (XInput bits): A is OK, X opens the folder. */
  void PadInput(uint16_t presses);
  /** OK was pressed. */
  bool Dismissed();
  /** Open folder was pressed (once per press); SetOpenFailed when it couldn't be. */
  bool TakeOpenRequest();
  void SetOpenFailed();

 private:
  bool Armed() const { return std::chrono::steady_clock::now() - opened_ >= kArmDelay; }
  std::string T(std::string_view key) const { return std::string(Tr(lang_, key)); }

  const fs::path copy_;
  const fs::path slot_folder_;
  const Lang lang_;
  const std::chrono::steady_clock::time_point opened_ = std::chrono::steady_clock::now();
  std::mutex mutex_;
  bool dismissed_ = false;
  bool open_requested_ = false;
  bool open_failed_ = false;
};

}  // namespace eatlead::launcher
