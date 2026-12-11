// eatlead launcher - the save picker's logic: the slot list, what is selected and what each press
// does. ui/slot_picker_dialog draws it and feeds it pad, keyboard and mouse input.
//
// Pad: up/down choose, A plays (or makes a new slot on the last row), Y renames, X deletes, BACK
// quits. Renaming on a pad: up/down change the letter, left/right move, X removes a letter.
// Deleting always asks first, with No selected.

#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "save_slots.h"

namespace eatlead::launcher {

enum class PickerInput { kUp, kDown, kLeft, kRight, kAccept, kBack, kRename, kDelete, kErase, kQuit };
enum class PickerScreen { kList, kRename, kConfirmDelete };

/** What the picker tells the player after an action; the dialog has the text. */
/**
 * kDeleteCancelled: the player said No to Windows' own "delete permanently?" and everything is still
 * there. kDeleteStopped: the same No, but part of the slot had already gone to the Recycle Bin.
 */
enum class PickerMessage {
  kNone, kInUse, kCreateFailed, kTooMany, kDeleteFailed, kRenameFailed, kDeleted, kDeleteCancelled, kDeleteStopped
};

/** The end of the UTF-8 character starting at at: the pad edits whole characters, never bytes. */
size_t CharEnd(const std::string& text, size_t at);
/** The start of the UTF-8 character before at. */
size_t CharStartBefore(const std::string& text, size_t at);

struct PickerSlot {
  int number = 1;
  std::string name;  ///< The player's name for it, empty for the default ("Save 2").
  SlotProgress progress;
  bool in_use = false;  ///< Another copy of the game is playing it.
};

class SlotPicker {
 public:
  /** The letters a pad cycles through when renaming. */
  static constexpr std::string_view kPadLetters =
      " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-!'.";

  SlotPicker(SlotLayout layout, int current, SlotMetadata metadata, TrashFunction trash);

  /** Reads the slots again (folders, saves, locks). When the selected slot is gone, a slot stays selected, not "New". */
  void Refresh();
  void Handle(PickerInput input);

  const std::vector<PickerSlot>& Slots() const { return slots_; }
  /** 0 to Slots().size(); the last value is the "New save slot" row. */
  size_t Cursor() const { return cursor_; }
  bool CursorOnNew() const { return cursor_ >= slots_.size(); }
  const PickerSlot* Selected() const { return CursorOnNew() ? nullptr : &slots_[cursor_]; }
  void SetCursor(size_t row);
  PickerScreen Screen() const { return screen_; }

  /** The actions, for the dialog's buttons; the pad and keys come through Handle. */
  void Play();
  /** The chosen slot was taken by another copy before this one could lock it: back to the list, saying so. */
  void Taken();
  void NewSlot();
  void BeginRename();
  void BeginDelete();
  void CommitRename();
  void CancelRename();
  /** The delete question: true only for the player's explicit yes. */
  void Answer(bool yes);
  bool ConfirmOnYes() const { return confirm_yes_; }
  void SetConfirmOnYes(bool yes) { confirm_yes_ = yes; }

  /** The name being typed. Keyboard text goes straight in; the pad edits one letter at a time. */
  std::string& RenameText() { return rename_text_; }
  size_t RenameCursor() const { return std::min(rename_cursor_, rename_text_.size()); }
  /** After keyboard typing: the pad's letter cursor goes to the end. */
  void TypedRename() { rename_cursor_ = rename_text_.size(); }

  /** The slot chosen to play, once the player chose. */
  std::optional<int> Chosen() const { return chosen_; }
  bool QuitRequested() const { return quit_; }
  PickerMessage Message() const { return message_; }
  const std::string& Detail() const { return detail_; }
  const SlotMetadata& Metadata() const { return metadata_; }
  const SlotLayout& Layout() const { return layout_; }
  /** Lines for the log about what changed since the last call. */
  std::vector<std::string> TakeLog() { return std::exchange(log_, {}); }

 private:
  void SetMessage(PickerMessage message, std::string detail = {});
  void Move(int step);
  void PadLetter(int step);
  bool SaveMetadata();

  SlotLayout layout_;
  SlotMetadata metadata_;
  TrashFunction trash_;
  std::vector<PickerSlot> slots_;
  size_t cursor_ = 0;
  PickerScreen screen_ = PickerScreen::kList;
  bool confirm_yes_ = false;
  std::string rename_text_;
  size_t rename_cursor_ = 0;
  std::optional<int> chosen_;
  bool quit_ = false;
  PickerMessage message_ = PickerMessage::kNone;
  std::string detail_;
  std::vector<std::string> log_;
};

/**
 * A controller's buttons (XInput bits) to picker inputs. Presses come from the input system's press
 * queue, so a tap between two frames isn't lost; a direction held on the D-pad or left stick
 * repeats, like the game's own menus.
 */
class PickerPad {
 public:
  static constexpr uint16_t kUp = 0x0001, kDown = 0x0002, kLeft = 0x0004, kRight = 0x0008, kBack = 0x0020,
                            kA = 0x1000, kB = 0x2000, kX = 0x4000, kY = 0x8000;
  static constexpr double kRepeatDelay = 0.40;
  static constexpr double kRepeatInterval = 0.12;

  /**
   * presses: buttons that went down since the last call. held: buttons down now. lx, ly: the left
   * stick. now_s: seconds on a steady clock.
   */
  std::vector<PickerInput> Update(PickerScreen screen, uint16_t presses, uint16_t held, int16_t lx, int16_t ly,
                                  double now_s);

 private:
  int held_direction_ = -1;
  double next_repeat_ = 0.0;
  bool repeat_blocked_ = false;
  PickerScreen screen_ = PickerScreen::kList;
};

}  // namespace eatlead::launcher
