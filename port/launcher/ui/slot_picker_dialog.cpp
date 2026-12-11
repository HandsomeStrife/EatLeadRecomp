// eatlead launcher - "Choose a save"

#include "slot_picker_dialog.h"

#include <cstdlib>
#include <ctime>
#include <format>

#include <imgui.h>

#include <rex/platform/locale.h>
#include <rex/settings_registry.h>

namespace eatlead::launcher {

namespace {

std::string LocalTime(std::chrono::system_clock::time_point when) {
  const std::time_t time = std::chrono::system_clock::to_time_t(when);
  std::tm local{};
#ifdef _WIN32
  localtime_s(&local, &time);
#else
  localtime_r(&time, &local);
#endif
  char text[32];
  std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &local);
  return text;
}

}  // namespace

Lang LauncherLanguage() {
  int value = 1;
  if (auto setting = REX_SETTINGS().Find("kernel.user_language")) {
    value = std::atoi((*setting)->GetText().c_str());
  }
  if (value != 0) return LangFromXLanguage(value);
  // 0 follows the system, as the SDK resolves it for the game: its first preferred language.
  const auto locales = rex::platform::GetPreferredLocales();
  const std::string language = locales.empty() ? std::string() : locales.front().language;
  if (language == "fr") return Lang::kFrench;
  if (language == "de") return Lang::kGerman;
  if (language == "it") return Lang::kItalian;
  if (language == "es") return Lang::kSpanish;
  return Lang::kEnglish;
}

void SlotPickerDialog::OnInputEvent(rex::InputEvent& event) {
  LatchedDialog::OnInputEvent(event);
  using Type = rex::InputEvent::Type;
  if (event.type == Type::kKeyUp && event.key == rex::VirtualKey::kEscape) {
    std::lock_guard lock(keys_mutex_);
    escape_released_ = true;
  }
  if (event.type != Type::kKeyDown) return;
  std::optional<PickerInput> input;
  switch (event.key) {
    case rex::VirtualKey::kUp: input = PickerInput::kUp; break;
    case rex::VirtualKey::kDown: input = PickerInput::kDown; break;
    case rex::VirtualKey::kLeft: input = PickerInput::kLeft; break;
    case rex::VirtualKey::kRight: input = PickerInput::kRight; break;
    case rex::VirtualKey::kF2: input = PickerInput::kRename; break;
    case rex::VirtualKey::kDelete: input = PickerInput::kDelete; break;
    default: break;
  }
  // Key downs (with the system's repeat), queued: at ten frames a second a quick tap would be over
  // before ImGui saw it.
  if (input) {
    std::lock_guard lock(keys_mutex_);
    keys_.push_back(*input);
  }
}

void SlotPickerDialog::PadInput(const std::vector<PickerInput>& inputs) {
  std::lock_guard lock(mutex_);
  for (PickerInput input : inputs) {
    const bool editing = picker_.Screen() == PickerScreen::kRename;
    const std::string before = picker_.RenameText();
    picker_.Handle(input);
    // ImGui keeps its own copy of an active text field: it takes the pad's edit in DrawRename, so
    // typing afterwards can't put the old text back.
    if (editing && picker_.Screen() == PickerScreen::kRename && picker_.RenameText() != before) sync_name_ = true;
  }
  scroll_to_cursor_ = true;
}

PickerScreen SlotPickerDialog::Screen() {
  std::lock_guard lock(mutex_);
  return picker_.Screen();
}

std::string SlotPickerDialog::SlotName(const PickerSlot& slot) const {
  return slot.name.empty() ? Fill(Tr(lang_, "slots.default_name"), "n", std::to_string(slot.number)) : slot.name;
}

std::string SlotPickerDialog::ProgressText(const PickerSlot& slot) const {
  std::string text;
  switch (slot.progress.state) {
    case SlotState::kEmpty: return T("slots.new_game");
    case SlotState::kStarted: text = T("slots.started"); break;
    case SlotState::kSaved:
      if (slot.progress.damaged) {
        text = T("slots.damaged");
      } else if (slot.progress.chapter) {
        text = Fill(Tr(lang_, "slots.chapter"), "n", std::to_string(*slot.progress.chapter));
      } else {
        text = T("slots.saved");
      }
      break;
  }
  if (slot.progress.last_played) {
    text += "  ·  " + Fill(Tr(lang_, "slots.last_played"), "time", LocalTime(*slot.progress.last_played));
  }
  return text;
}

std::string SlotPickerDialog::MessageText() const {
  const std::string detail = picker_.Detail();
  switch (picker_.Message()) {
    case PickerMessage::kNone: return {};
    case PickerMessage::kInUse: return T("slots.msg_in_use");
    case PickerMessage::kCreateFailed: return Fill(Tr(lang_, "slots.msg_create_failed"), "detail", detail);
    case PickerMessage::kTooMany: return T("slots.msg_too_many");
    case PickerMessage::kDeleteFailed: return Fill(Tr(lang_, "slots.msg_delete_failed"), "detail", detail);
    case PickerMessage::kRenameFailed: return Fill(Tr(lang_, "slots.msg_rename_failed"), "detail", detail);
    case PickerMessage::kDeleted: return T("slots.msg_deleted");
    case PickerMessage::kDeleteCancelled: return T("slots.msg_delete_cancelled");
    case PickerMessage::kDeleteStopped: return T("slots.msg_delete_stopped");
  }
  return {};
}

void SlotPickerDialog::Keyboard() {
  std::vector<PickerInput> keys;
  bool escape = false;
  {
    std::lock_guard lock(keys_mutex_);
    keys.swap(keys_);
    escape = std::exchange(escape_released_, false);
  }
  const bool enter = EnterThisFrame();
  switch (picker_.Screen()) {
    case PickerScreen::kList:
      for (PickerInput key : keys) {
        if (key == PickerInput::kUp || key == PickerInput::kDown || key == PickerInput::kRename ||
            key == PickerInput::kDelete) {
          picker_.Handle(key);
          scroll_to_cursor_ = true;
        }
      }
      if (picker_.Screen() != PickerScreen::kList) break;
      if (enter) picker_.Handle(PickerInput::kAccept);
      if (escape) picker_.Handle(PickerInput::kQuit);
      break;
    case PickerScreen::kRename:
      // The text field has the arrows and Delete; Enter and Esc (on release) finish.
      if (enter) picker_.CommitRename();
      if (escape) picker_.CancelRename();
      break;
    case PickerScreen::kConfirmDelete:
      for (PickerInput key : keys) {
        if (key == PickerInput::kLeft || key == PickerInput::kRight || key == PickerInput::kUp ||
            key == PickerInput::kDown) {
          picker_.Handle(key);
        }
      }
      if (escape) {
        picker_.Answer(false);
      } else if (enter) {
        picker_.Answer(picker_.ConfirmOnYes());
      }
      break;
  }
}

void SlotPickerDialog::DrawList(float width) {
  Wrapped(T("slots.intro"));
  ImGui::Spacing();
  if (const std::string message = MessageText(); !message.empty()) {
    // The player's own choices read calmly; only failures are warnings.
    const PickerMessage kind = picker_.Message();
    kind == PickerMessage::kDeleted || kind == PickerMessage::kDeleteCancelled ? Wrapped(message) : Warning(message);
    ImGui::Spacing();
  }
  const float line = ImGui::GetTextLineHeightWithSpacing();
  const float row_height = line * 2.0f + 10.0f * UiScale();
  const float new_height = line + 10.0f * UiScale();
  const auto& slots = picker_.Slots();
  // Scrolls once there are more slots than fit in half the window.
  const float list_height = slots.size() * (row_height + ImGui::GetStyle().ItemSpacing.y) + new_height +
                            ImGui::GetStyle().ItemSpacing.y;
  ImGui::BeginChild("##slots", ImVec2(width, std::min(list_height, ImGui::GetIO().DisplaySize.y * 0.5f)));
  // A child window starts at font scale 1: the dialog's own scale, or the rows' text is small.
  ImGui::SetWindowFontScale(BaseFontScale());
  for (size_t i = 0; i < slots.size(); ++i) {
    const PickerSlot& slot = slots[i];
    const bool selected = picker_.Cursor() == i;
    ImGui::PushID(static_cast<int>(slot.number));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (Clicked(ImGui::Selectable("##slot", selected, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, row_height)))) {
      picker_.SetCursor(i);
      if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) picker_.Play();
    }
    if (selected && scroll_to_cursor_) ImGui::SetScrollHereY();
    const ImVec2 after = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(at.x + 10.0f * UiScale(), at.y + 5.0f * UiScale()));
    ImGui::TextUnformatted(SlotName(slot).c_str());
    if (slot.in_use) {
      ImGui::SameLine();
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.72f, 0.3f, 1.0f));
      ImGui::TextUnformatted(("  " + T("slots.in_use")).c_str());
      ImGui::PopStyleColor();
    }
    ImGui::SetCursorScreenPos(ImVec2(at.x + 10.0f * UiScale(), at.y + 5.0f * UiScale() + line));
    ImGui::TextDisabled("%s", ProgressText(slot).c_str());
    ImGui::SetCursorScreenPos(after);
    ImGui::PopID();
  }
  const bool on_new = picker_.CursorOnNew();
  if (Clicked(ImGui::Selectable(T("slots.new_slot").c_str(), on_new, ImGuiSelectableFlags_AllowDoubleClick,
                                ImVec2(0, new_height)))) {
    picker_.SetCursor(slots.size());
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) picker_.NewSlot();
  }
  if (on_new && scroll_to_cursor_) ImGui::SetScrollHereY();
  scroll_to_cursor_ = false;
  ImGui::EndChild();
  if (on_new) ImGui::TextDisabled("%s", T("slots.new_slot_help").c_str());

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  const PickerSlot* selected = picker_.Selected();
  if (on_new) {
    if (Button(T("slots.create").c_str())) picker_.NewSlot();
  } else if (selected) {
    if (Button(T("slots.play").c_str(), !selected->in_use)) picker_.Play();
    ImGui::SameLine();
    if (Button(T("slots.rename").c_str())) picker_.BeginRename();
    ImGui::SameLine();
    if (Button(T("slots.delete").c_str(), !selected->in_use)) picker_.BeginDelete();
  }
  ImGui::SameLine();
  if (Button(T("slots.quit").c_str())) picker_.Handle(PickerInput::kQuit);

  ImGui::Spacing();
  // "New save slot" can't be renamed or deleted, so its hints don't offer it.
  if (on_new) {
    ImGui::TextDisabled("%s", std::format("{}:  A {}  ·  BACK {}", T("slots.controller"), T("slots.create"),
                                          T("slots.quit"))
                                  .c_str());
    ImGui::TextDisabled("%s", std::format("{}:  {} {}  ·  {} {}", T("slots.keyboard"), Tr(lang_, "key.Return"),
                                          T("slots.create"), Tr(lang_, "key.Escape"), T("slots.quit"))
                                  .c_str());
    return;
  }
  ImGui::TextDisabled("%s", std::format("{}:  A {}  ·  Y {}  ·  X {}  ·  BACK {}", T("slots.controller"),
                                        T("slots.play"), T("slots.rename"), T("slots.delete"), T("slots.quit"))
                                .c_str());
  ImGui::TextDisabled("%s", std::format("{}:  {} {}  ·  F2 {}  ·  {} {}  ·  {} {}", T("slots.keyboard"),
                                        Tr(lang_, "key.Return"), T("slots.play"), T("slots.rename"),
                                        Tr(lang_, "key.Delete"), T("slots.delete"), Tr(lang_, "key.Escape"),
                                        T("slots.quit"))
                                .c_str());
}

void SlotPickerDialog::DrawRename() {
  const PickerSlot* slot = picker_.Selected();
  if (!slot) return;
  Wrapped(Fill(Tr(lang_, "slots.rename_title"), "name", SlotName(*slot)));
  ImGui::Spacing();
  char buffer[kMaxSlotNameBytes + 1] = {};
  const std::string& text = picker_.RenameText();
  text.copy(buffer, std::min(text.size(), kMaxSlotNameBytes));
  if (std::exchange(focus_name_, false)) ImGui::SetKeyboardFocusHere();
  ImGui::SetNextItemWidth(-1);
  // Called only while the field is active: replaces its text with the pad's edit, cursor at the
  // end and nothing selected, so the next key types after it.
  const auto sync = [](ImGuiInputTextCallbackData* data) {
    auto* dialog = static_cast<SlotPickerDialog*>(data->UserData);
    if (!std::exchange(dialog->sync_name_, false)) return 0;
    const std::string& text = dialog->picker_.RenameText();
    data->DeleteChars(0, data->BufTextLen);
    data->InsertChars(0, text.data(), text.data() + std::min(text.size(), kMaxSlotNameBytes));
    data->CursorPos = data->SelectionStart = data->SelectionEnd = data->BufTextLen;
    return 0;
  };
  ImGui::InputText("##name", buffer, sizeof(buffer), ImGuiInputTextFlags_CallbackAlways, sync, this);
  sync_name_ = false;  // an inactive field already drew from buffer
  if (ImGui::IsItemEdited()) {
    picker_.RenameText() = buffer;
    picker_.TypedRename();
  }
  // Where the controller's letter cursor is: the letter in brackets, or [_] for a new one.
  const std::string& now = picker_.RenameText();
  const size_t at = picker_.RenameCursor();
  const size_t end = CharEnd(now, at);
  const std::string pad_view =
      now.substr(0, at) + "[" + (at < now.size() ? now.substr(at, end - at) : "_") + "]" + now.substr(end);
  ImGui::TextDisabled("%s", pad_view.c_str());
  ImGui::Spacing();
  Wrapped(T("slots.rename_hint"));
  ImGui::TextDisabled("%s", T("slots.rename_pad").c_str());
  ImGui::Spacing();
  if (Button(T("slots.ok").c_str())) picker_.CommitRename();
  ImGui::SameLine();
  if (Button(T("slots.cancel").c_str())) picker_.CancelRename();
  ImGui::Spacing();
  ImGui::TextDisabled("%s", std::format("{}:  A {}  ·  B {}", T("slots.controller"), T("slots.ok"), T("slots.cancel")).c_str());
  ImGui::TextDisabled("%s", std::format("{}:  {} {}  ·  {} {}", T("slots.keyboard"), Tr(lang_, "key.Return"),
                                        T("slots.ok"), Tr(lang_, "key.Escape"), T("slots.cancel"))
                                .c_str());
}

void SlotPickerDialog::DrawConfirm() {
  const PickerSlot* slot = picker_.Selected();
  if (!slot) return;
  const char* question = slot->number == 1 ? "slots.confirm_clear" : "slots.confirm_delete";
  Warning(Fill(Tr(lang_, question), "name", SlotName(*slot)));
#ifdef _WIN32
  Wrapped(T("slots.where_bin"));
#else
  Wrapped(T("slots.where_folder"));
#endif
  ImGui::Spacing();
  const ImVec4 highlight = ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive);
  // The choice the controller and arrow keys are on is lit; No starts lit.
  const bool yes = picker_.ConfirmOnYes();
  if (!yes) ImGui::PushStyleColor(ImGuiCol_Button, highlight);
  const bool no_pressed = Button(T("prompt.no").c_str());
  if (!yes) ImGui::PopStyleColor();
  ImGui::SameLine();
  if (yes) ImGui::PushStyleColor(ImGuiCol_Button, highlight);
  const bool yes_pressed = DangerButton(T("slots.yes_delete").c_str());
  if (yes) ImGui::PopStyleColor();
  if (no_pressed) {
    picker_.Answer(false);
  } else if (yes_pressed) {
    picker_.Answer(true);
  }
  ImGui::Spacing();
  ImGui::TextDisabled("%s", std::format("{}:  A {}  ·  B {}", T("slots.controller"), Tr(lang_, "prompt.select"),
                                        Tr(lang_, "prompt.no"))
                                .c_str());
  ImGui::TextDisabled("%s", std::format("{}:  {} {}  ·  {} {}", T("slots.keyboard"), Tr(lang_, "key.Return"),
                                        Tr(lang_, "prompt.select"), Tr(lang_, "key.Escape"), Tr(lang_, "prompt.no"))
                                .c_str());
}

bool SlotPickerDialog::Draw(ImGuiIO& io) {
  std::lock_guard lock(mutex_);
  BeginLatchedFrame(io);
  if (picker_.Chosen() || picker_.QuitRequested()) return false;
  const PickerScreen before = picker_.Screen();
  // A screen change drops a latched click or Enter, so one press can't act twice.
  if (before != last_screen_) {
    SuppressLatchedClicks();
    {
      std::lock_guard keys(keys_mutex_);
      keys_.clear();
      escape_released_ = false;
    }
    if (before == PickerScreen::kRename) focus_name_ = true;
    last_screen_ = before;
  }
  const float width = BeginPanel(io, "##eatlead_slots");
  Heading(T("slots.title").c_str());
  switch (before) {
    case PickerScreen::kList: DrawList(width); break;
    case PickerScreen::kRename: DrawRename(); break;
    case PickerScreen::kConfirmDelete: DrawConfirm(); break;
  }
  if (picker_.Screen() == before) Keyboard();
  EndPanel();
  return true;
}

}  // namespace eatlead::launcher
