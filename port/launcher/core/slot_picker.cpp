// eatlead launcher - the save picker's logic

#include "slot_picker.h"

#include <algorithm>
#include <cstdlib>
#include <format>

namespace eatlead::launcher {

size_t CharEnd(const std::string& text, size_t at) {
  if (at >= text.size()) return text.size();
  size_t end = at + 1;
  while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) ++end;
  return end;
}

size_t CharStartBefore(const std::string& text, size_t at) {
  if (at == 0) return 0;
  size_t start = at - 1;
  while (start > 0 && (static_cast<unsigned char>(text[start]) & 0xC0) == 0x80) --start;
  return start;
}

SlotPicker::SlotPicker(SlotLayout layout, int current, SlotMetadata metadata, TrashFunction trash)
    : layout_(std::move(layout)), metadata_(std::move(metadata)), trash_(std::move(trash)) {
  Refresh();
  for (size_t i = 0; i < slots_.size(); ++i) {
    if (slots_[i].number == current) cursor_ = i;
  }
}

void SlotPicker::Refresh() {
  const int selected = Selected() ? Selected()->number : 0;
  slots_.clear();
  for (int number : ListSlots(layout_)) {
    PickerSlot slot;
    slot.number = number;
    if (auto name = metadata_.names.find(number); name != metadata_.names.end()) slot.name = name->second;
    slot.progress = ReadProgress(layout_.Root(number));
    slot.in_use = SlotInUse(layout_, number);
    slots_.push_back(std::move(slot));
  }
  cursor_ = std::min(cursor_, slots_.size());
  for (size_t i = 0; i < slots_.size(); ++i) {
    if (slots_[i].number == selected) cursor_ = i;
  }
  // The last slot deleted: Enter should play the one above it, not make a new slot.
  if (selected != 0 && CursorOnNew() && !slots_.empty()) cursor_ = slots_.size() - 1;
}

void SlotPicker::SetMessage(PickerMessage message, std::string detail) {
  message_ = message;
  detail_ = std::move(detail);
}

void SlotPicker::SetCursor(size_t row) {
  if (screen_ != PickerScreen::kList) return;
  cursor_ = std::min(row, slots_.size());
}

void SlotPicker::Move(int step) {
  const size_t rows = slots_.size() + 1;  // with "New save slot"
  if (step < 0 && cursor_ > 0) --cursor_;
  if (step > 0 && cursor_ + 1 < rows) ++cursor_;
}

void SlotPicker::Handle(PickerInput input) {
  switch (screen_) {
    case PickerScreen::kList:
      switch (input) {
        case PickerInput::kUp: Move(-1); break;
        case PickerInput::kDown: Move(1); break;
        case PickerInput::kAccept: CursorOnNew() ? NewSlot() : Play(); break;
        case PickerInput::kRename: BeginRename(); break;
        case PickerInput::kDelete: BeginDelete(); break;
        case PickerInput::kQuit: quit_ = true; break;
        default: break;
      }
      break;
    case PickerScreen::kRename:
      switch (input) {
        case PickerInput::kUp: PadLetter(1); break;
        case PickerInput::kDown: PadLetter(-1); break;
        case PickerInput::kLeft:
          rename_cursor_ = CharStartBefore(rename_text_, RenameCursor());
          break;
        case PickerInput::kRight:
          // One past the end is where a new letter goes.
          if (RenameCursor() < rename_text_.size()) rename_cursor_ = CharEnd(rename_text_, RenameCursor());
          break;
        case PickerInput::kErase:
          if (RenameCursor() < rename_text_.size()) {
            rename_text_.erase(RenameCursor(), CharEnd(rename_text_, RenameCursor()) - RenameCursor());
          } else if (!rename_text_.empty()) {
            rename_cursor_ = CharStartBefore(rename_text_, rename_text_.size());
            rename_text_.erase(rename_cursor_);
          }
          break;
        case PickerInput::kAccept: CommitRename(); break;
        case PickerInput::kBack: CancelRename(); break;
        default: break;
      }
      break;
    case PickerScreen::kConfirmDelete:
      switch (input) {
        case PickerInput::kUp:
        case PickerInput::kDown:
        case PickerInput::kLeft:
        case PickerInput::kRight: confirm_yes_ = !confirm_yes_; break;
        case PickerInput::kAccept: Answer(confirm_yes_); break;
        case PickerInput::kBack: Answer(false); break;
        default: break;
      }
      break;
  }
}

void SlotPicker::Play() {
  const PickerSlot* slot = Selected();
  if (!slot || screen_ != PickerScreen::kList) return;
  // Looked at again now: another copy may have started on it since the list was read.
  if (SlotInUse(layout_, slot->number)) {
    Refresh();
    SetMessage(PickerMessage::kInUse);
    return;
  }
  chosen_ = slot->number;
  log_.push_back(std::format("slot {} chosen", slot->number));
}

void SlotPicker::Taken() {
  if (!chosen_) return;
  log_.push_back(std::format("slot {} was taken by another copy meanwhile", *chosen_));
  const int number = *chosen_;
  chosen_.reset();
  Refresh();
  // The lock may only have been held for a moment (another copy's picker checking it): then it's free
  // again and playable, so don't say otherwise.
  const auto slot = std::find_if(slots_.begin(), slots_.end(), [&](const PickerSlot& s) { return s.number == number; });
  if (slot != slots_.end() && slot->in_use) SetMessage(PickerMessage::kInUse);
}

void SlotPicker::NewSlot() {
  if (screen_ != PickerScreen::kList) return;
  auto created = CreateSlot(layout_);
  if (!created) {
    SetMessage(ListSlots(layout_).size() >= static_cast<size_t>(kMaxSlots) ? PickerMessage::kTooMany
                                                                           : PickerMessage::kCreateFailed,
               created.error());
    log_.push_back("new slot failed: " + created.error());
    return;
  }
  Refresh();
  for (size_t i = 0; i < slots_.size(); ++i) {
    if (slots_[i].number == *created) cursor_ = i;
  }
  SetMessage(PickerMessage::kNone);
  log_.push_back(std::format("slot {} created (empty)", *created));
}

void SlotPicker::BeginRename() {
  const PickerSlot* slot = Selected();
  if (!slot || screen_ != PickerScreen::kList) return;
  rename_text_ = slot->name;
  rename_cursor_ = rename_text_.size();
  screen_ = PickerScreen::kRename;
  SetMessage(PickerMessage::kNone);
}

void SlotPicker::PadLetter(int step) {
  const size_t at = RenameCursor();
  if (at == rename_text_.size()) {
    if (rename_text_.size() >= kMaxSlotNameBytes) return;
    // A new letter: up starts at A, down at the end of the list.
    rename_text_.push_back(step > 0 ? 'A' : kPadLetters.back());
    rename_cursor_ = at;
    return;
  }
  const size_t end = CharEnd(rename_text_, at);
  const size_t found = end == at + 1 ? kPadLetters.find(rename_text_[at]) : std::string_view::npos;
  const size_t count = kPadLetters.size();
  // A letter the pad doesn't have (typed on a keyboard, é say) starts the cycle again, as a whole.
  const size_t index = found == std::string_view::npos ? 0 : (found + count + (step > 0 ? 1 : count - 1)) % count;
  rename_text_.replace(at, end - at, 1, kPadLetters[index]);
}

bool SlotPicker::SaveMetadata() {
  auto saved = metadata_.Save(layout_.MetadataFile());
  if (!saved) {
    SetMessage(PickerMessage::kRenameFailed, saved.error());
    log_.push_back("couldn't save the slot names: " + saved.error());
  }
  return saved.has_value();
}

void SlotPicker::CommitRename() {
  if (screen_ != PickerScreen::kRename) return;
  const PickerSlot* slot = Selected();
  screen_ = PickerScreen::kList;
  if (!slot) return;
  const std::string name = CleanSlotName(rename_text_);
  const std::string previous = slot->name;
  // An empty name goes back to the default one.
  if (name.empty()) {
    metadata_.names.erase(slot->number);
  } else {
    metadata_.names[slot->number] = name;
  }
  if (!SaveMetadata()) {
    if (previous.empty()) {
      metadata_.names.erase(slot->number);
    } else {
      metadata_.names[slot->number] = previous;
    }
    return;
  }
  log_.push_back(std::format("slot {} renamed", slot->number));
  Refresh();
}

void SlotPicker::CancelRename() {
  if (screen_ == PickerScreen::kRename) screen_ = PickerScreen::kList;
}

void SlotPicker::BeginDelete() {
  const PickerSlot* slot = Selected();
  if (!slot || screen_ != PickerScreen::kList) return;
  if (slot->in_use || SlotInUse(layout_, slot->number)) {
    Refresh();
    SetMessage(PickerMessage::kInUse);
    return;
  }
  screen_ = PickerScreen::kConfirmDelete;
  confirm_yes_ = false;  // No is selected: a stray A press deletes nothing.
  SetMessage(PickerMessage::kNone);
}

void SlotPicker::Answer(bool yes) {
  if (screen_ != PickerScreen::kConfirmDelete) return;
  screen_ = PickerScreen::kList;
  const PickerSlot* slot = Selected();
  if (!yes || !slot) return;
  const int number = slot->number;
  SlotMetadata updated = metadata_;
  const std::vector<fs::path> paths = SlotDataToDelete(layout_, number);
  auto deleted = DeleteSlot(layout_, number, updated, trash_);
  if (!deleted && deleted.error() == kTrashCancelled) {
    // The player's own No to Windows' question. Windows may have recycled part of slot 1 first.
    const bool all_kept = std::all_of(paths.begin(), paths.end(), [](const fs::path& path) {
      std::error_code ec;
      return fs::symlink_status(path, ec).type() != fs::file_type::not_found;
    });
    SetMessage(all_kept ? PickerMessage::kDeleteCancelled : PickerMessage::kDeleteStopped);
    log_.push_back(std::format("slot {} not deleted: the player cancelled{}", number,
                               all_kept ? "" : " (part of it is already in the Recycle Bin)"));
    Refresh();
    return;
  }
  if (!deleted) {
    SetMessage(PickerMessage::kDeleteFailed, deleted.error());
    log_.push_back(std::format("slot {} not deleted: {}", number, deleted.error()));
    Refresh();
    return;
  }
  metadata_ = std::move(updated);
  (void)SaveMetadata();
  log_.push_back(std::format("slot {} deleted", number));
  Refresh();
  SetMessage(PickerMessage::kDeleted);
}

namespace {

/** 0 up, 1 down, 2 left, 3 right, or -1: the D-pad first, then the stick past half way. */
int Direction(uint16_t buttons, int16_t lx, int16_t ly) {
  if (buttons & PickerPad::kUp) return 0;
  if (buttons & PickerPad::kDown) return 1;
  if (buttons & PickerPad::kLeft) return 2;
  if (buttons & PickerPad::kRight) return 3;
  constexpr int kHalf = 16384;
  if (std::abs(ly) >= std::abs(lx)) {
    if (ly >= kHalf) return 0;
    if (ly <= -kHalf) return 1;
  } else {
    if (lx <= -kHalf) return 2;
    if (lx >= kHalf) return 3;
  }
  return -1;
}

}  // namespace

std::vector<PickerInput> PickerPad::Update(PickerScreen screen, uint16_t presses, uint16_t held, int16_t lx,
                                           int16_t ly, double now_s) {
  std::vector<PickerInput> inputs;
  constexpr PickerInput kDirections[] = {PickerInput::kUp, PickerInput::kDown, PickerInput::kLeft, PickerInput::kRight};
  const int pressed = Direction(presses, 0, 0);
  const int direction = Direction(held, lx, ly);
  if (screen != screen_) {
    // A direction still held from the last screen (scrolling the list when X opened the delete
    // question) must not repeat into this one and flip its answer: it waits to be let go.
    screen_ = screen;
    held_direction_ = direction;
    repeat_blocked_ = direction >= 0;
  }
  // Directions before buttons: a tap and X in one poll move, then ask, never answer the question.
  if (pressed >= 0) {
    // A D-pad tap, even one already released.
    inputs.push_back(kDirections[pressed]);
    held_direction_ = pressed;
    repeat_blocked_ = false;
    next_repeat_ = now_s + kRepeatDelay;
  } else if (direction != held_direction_) {
    held_direction_ = direction;
    repeat_blocked_ = false;
    if (direction >= 0) {
      inputs.push_back(kDirections[direction]);
      next_repeat_ = now_s + kRepeatDelay;
    }
  } else if (direction >= 0 && !repeat_blocked_ && now_s >= next_repeat_) {
    inputs.push_back(kDirections[direction]);
    next_repeat_ = now_s + kRepeatInterval;
  }
  const bool list = screen == PickerScreen::kList;
  if (presses & kA) inputs.push_back(PickerInput::kAccept);
  if (presses & kB) inputs.push_back(PickerInput::kBack);
  if (presses & kX) {
    if (list) inputs.push_back(PickerInput::kDelete);
    if (screen == PickerScreen::kRename) inputs.push_back(PickerInput::kErase);
  }
  if ((presses & kY) && list) inputs.push_back(PickerInput::kRename);
  if (presses & kBack) inputs.push_back(list ? PickerInput::kQuit : PickerInput::kBack);
  return inputs;
}

}  // namespace eatlead::launcher
