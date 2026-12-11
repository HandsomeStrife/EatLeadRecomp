// eatlead launcher - "Choose a save": the save slot picker before the title starts
//
// Draws core/slot_picker in the launcher's panel style, in the game's language. Keyboard and mouse
// come through ImGui; the controller is read by the launcher's loop (PadInput), so this dialog
// doesn't take exclusive input: that would hide the pads from it.

#pragma once

#include <mutex>
#include <vector>

#include "core/slot_picker.h"
#include "eatlead_strings.h"
#include "latched_dialog.h"

namespace eatlead::launcher {

class SlotPickerDialog final : public LatchedDialog {
 public:
  SlotPickerDialog(SlotPicker& picker, Lang lang) : picker_(picker), lang_(lang) {}

  bool WantsExclusiveInput() const override { return false; }
  void OnInputEvent(rex::InputEvent& event) override;
  bool Draw(ImGuiIO& io) override;
  void OnClose() override {}

  /** Controller inputs, from the launcher's loop. */
  void PadInput(const std::vector<PickerInput>& inputs);
  /** For the launcher's loop: the screen the pad is on. */
  PickerScreen Screen();
  std::unique_lock<std::mutex> Lock() { return std::unique_lock(mutex_); }

 private:
  std::string SlotName(const PickerSlot& slot) const;
  std::string ProgressText(const PickerSlot& slot) const;
  std::string MessageText() const;
  void DrawList(float width);
  void DrawRename();
  void DrawConfirm();
  void Keyboard();
  std::string T(std::string_view key) const { return std::string(Tr(lang_, key)); }

  SlotPicker& picker_;
  const Lang lang_;
  std::mutex mutex_;
  bool focus_name_ = false;
  bool scroll_to_cursor_ = true;
  PickerScreen last_screen_ = PickerScreen::kList;
  std::mutex keys_mutex_;  // input thread -> Draw
  std::vector<PickerInput> keys_;
  bool escape_released_ = false;
  bool sync_name_ = false;  // the pad changed the name: the active text field takes it
};

/** The game's language for the launcher: kernel.user_language, or the system's when that is 0. */
Lang LauncherLanguage();

}  // namespace eatlead::launcher
