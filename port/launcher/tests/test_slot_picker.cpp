// eatlead launcher tests - the save picker's logic (core/slot_picker.h): pad, keyboard and mouse
// all end up as these inputs and actions.

#include "core/slot_picker.h"
#include "fixtures.h"

using namespace eatlead::launcher;

namespace {

constexpr char kSave[] = "B13EBABEBABEBABE/445007EB/00000001/Eat Lead/Profile1/Save1.sav";

std::vector<uint8_t> FakeSave(uint32_t seed) { return test::Pattern(kSaveFileSize, seed); }

struct Fixture {
  SlotLayout layout;
  std::vector<fs::path> trashed;

  explicit Fixture(const std::string& name, int extra_slots = 1) : layout{test::TempDir(name)} {
    test::WriteBytes(layout.Root(1) / kSave, FakeSave(1));
    for (int slot = 2; slot <= 1 + extra_slots; ++slot) {
      test::WriteBytes(layout.Root(slot) / kSave, FakeSave(static_cast<uint32_t>(slot)));
    }
  }
  TrashFunction Trash() {
    return [this](const std::vector<fs::path>& paths, const fs::path& deleted) -> std::expected<void, std::string> {
      trashed.insert(trashed.end(), paths.begin(), paths.end());
      return MoveToTrash(paths, deleted);
    };
  }
  SlotPicker Picker(int current = 1, SlotMetadata metadata = {}) {
    return SlotPicker(layout, current, std::move(metadata), Trash());
  }
};

}  // namespace

TEST(picker_starts_on_the_current_slot_and_moves) {
  Fixture f("picker_moves", 2);
  SlotPicker picker = f.Picker(2);
  CHECK(picker.Slots().size() == 3);
  CHECK(picker.Selected() && picker.Selected()->number == 2);
  picker.Handle(PickerInput::kUp);
  picker.Handle(PickerInput::kUp);
  CHECK(picker.Cursor() == 0);  // stops at the top
  for (int i = 0; i < 5; ++i) picker.Handle(PickerInput::kDown);
  CHECK(picker.CursorOnNew() && !picker.Selected());  // stops on "New save slot"
  picker.SetCursor(1);  // a click
  CHECK(picker.Selected()->number == 2);
  picker.Handle(PickerInput::kAccept);
  CHECK(picker.Chosen() == 2);
}

TEST(picker_new_slot_row_makes_an_empty_slot_and_selects_it) {
  Fixture f("picker_new", 1);
  SlotPicker picker = f.Picker(1);
  picker.SetCursor(99);
  CHECK(picker.CursorOnNew());
  picker.Handle(PickerInput::kAccept);
  CHECK(!picker.Chosen());  // made, not started: the player sees it first
  CHECK(picker.Slots().size() == 3);
  CHECK(picker.Selected() && picker.Selected()->number == 3);
  CHECK(picker.Selected()->progress.state == SlotState::kEmpty);
  CHECK(fs::is_empty(f.layout.Root(3)));
  picker.Handle(PickerInput::kAccept);
  CHECK(picker.Chosen() == 3);
}

TEST(picker_delete_needs_an_explicit_yes) {
  Fixture f("picker_delete", 1);
  SlotPicker picker = f.Picker(1);
  picker.SetCursor(1);
  picker.Handle(PickerInput::kDelete);
  CHECK(picker.Screen() == PickerScreen::kConfirmDelete);
  CHECK(!picker.ConfirmOnYes());
  // A straight A press answers the selected No.
  picker.Handle(PickerInput::kAccept);
  CHECK(picker.Screen() == PickerScreen::kList && f.trashed.empty() && fs::exists(f.layout.Root(2) / kSave));
  // B (or Esc) is No too, even with Yes selected.
  picker.Handle(PickerInput::kDelete);
  picker.Handle(PickerInput::kRight);
  CHECK(picker.ConfirmOnYes());
  picker.Handle(PickerInput::kBack);
  CHECK(f.trashed.empty() && fs::exists(f.layout.Root(2) / kSave));
  // The rest of the picker doesn't act while the question is up.
  picker.Handle(PickerInput::kDelete);
  picker.Play();
  picker.NewSlot();
  CHECK(!picker.Chosen() && picker.Slots().size() == 2);
  // Yes, selected and pressed.
  picker.Handle(PickerInput::kLeft);
  CHECK(picker.ConfirmOnYes());
  picker.Handle(PickerInput::kAccept);
  CHECK(f.trashed == std::vector<fs::path>{f.layout.Root(2)});
  CHECK(picker.Slots().size() == 1 && picker.Message() == PickerMessage::kDeleted);
  CHECK(fs::exists(f.layout.Root(1) / kSave));
}

TEST(picker_delete_keeps_a_slot_selected) {
  // Deleting the last slot: Enter then plays the slot above, it doesn't make a new one (wincheck 2026-12-11).
  Fixture f("picker_delete_cursor", 2);
  SlotPicker picker = f.Picker(3);
  picker.Handle(PickerInput::kDelete);
  picker.Answer(true);
  CHECK(picker.Slots().size() == 2 && !picker.CursorOnNew());
  CHECK(picker.Selected() && picker.Selected()->number == 2);
  picker.Handle(PickerInput::kAccept);
  CHECK(picker.Chosen() == 2 && picker.Slots().size() == 2);
  // A slot in the middle: the one below it.
  Fixture g("picker_delete_cursor_mid", 2);
  SlotPicker middle = g.Picker(2);
  middle.Handle(PickerInput::kDelete);
  middle.Answer(true);
  CHECK(middle.Selected() && middle.Selected()->number == 3);
  // "New save slot" chosen on purpose stays chosen when the list is read again.
  middle.SetCursor(99);
  middle.Refresh();
  CHECK(middle.CursorOnNew());
}

TEST(picker_delete_cancelled_in_windows_question) {
  // Windows can't recycle it and asks "delete permanently?"; the player says No.
  Fixture f("picker_delete_cancel", 1);
  SlotMetadata metadata;
  metadata.names[2] = "Hard run";
  SlotPicker picker(f.layout, 2, metadata,
                    [](const std::vector<fs::path>&, const fs::path&) -> std::expected<void, std::string> {
                      return std::unexpected(std::string(kTrashCancelled));
                    });
  picker.Handle(PickerInput::kDelete);
  picker.Answer(true);
  CHECK(picker.Message() == PickerMessage::kDeleteCancelled && picker.Detail().empty());
  CHECK(picker.Screen() == PickerScreen::kList && picker.Slots().size() == 2);
  CHECK(picker.Selected() && picker.Selected()->number == 2 && picker.Selected()->name == "Hard run");
  CHECK(picker.Metadata().names.at(2) == "Hard run" && fs::exists(f.layout.Root(2) / kSave));
  CHECK(!picker.TakeLog().empty());
  // A real failure is still one.
  SlotPicker failing(f.layout, 2, metadata,
                     [](const std::vector<fs::path>&, const fs::path&) -> std::expected<void, std::string> {
                       return std::unexpected(std::string("Windows couldn't move it to the Recycle Bin (error 0x7c)"));
                     });
  failing.Handle(PickerInput::kDelete);
  failing.Answer(true);
  CHECK(failing.Message() == PickerMessage::kDeleteFailed);
}

TEST(picker_delete_cancelled_after_part_was_recycled) {
  // Slot 1 is several folders: Windows may recycle the first before asking about a later one.
  Fixture f("picker_delete_partly", 1);
  test::WriteBytes(f.layout.Root(1) / "save-backups/1/x", {1});
  SlotPicker picker(f.layout, 1, {},
                    [](const std::vector<fs::path>& paths, const fs::path& deleted) -> std::expected<void, std::string> {
                      CHECK(paths.size() == 2);
                      auto moved = MoveToTrash({paths.front()}, deleted);
                      if (!moved) return moved;
                      return std::unexpected(std::string(kTrashCancelled));
                    });
  picker.Handle(PickerInput::kDelete);
  picker.Answer(true);
  CHECK(picker.Message() == PickerMessage::kDeleteStopped);
  CHECK(fs::exists(f.layout.Root(1) / "save-backups/1/x") && !fs::exists(f.layout.Root(1) / kSave));
}

TEST(picker_slot_taken_after_choosing_goes_back_to_the_list) {
  // Chosen while free, then another copy locked it first: the launcher reopens the picker, which
  // says why, instead of the program closing with only a log line.
  Fixture f("picker_taken", 1);
  SlotPicker picker = f.Picker(2);
  picker.Handle(PickerInput::kAccept);
  CHECK(picker.Chosen() == 2);
  picker.Taken();  // held only for a moment: free again, so no "in use"
  CHECK(!picker.Chosen() && picker.Message() == PickerMessage::kNone && !picker.Slots()[1].in_use);
  picker.Handle(PickerInput::kAccept);
  CHECK(picker.Chosen() == 2);
  SlotLock other;
  CHECK(other.TryLock(f.layout, 2));
  picker.Taken();
  CHECK(!picker.Chosen() && picker.Message() == PickerMessage::kInUse);
  CHECK(picker.Screen() == PickerScreen::kList && picker.Slots()[1].in_use);
  CHECK(picker.TakeLog().back() == "slot 2 was taken by another copy meanwhile");
  picker.Handle(PickerInput::kAccept);  // still held: still refused
  CHECK(!picker.Chosen());
  other.Unlock();
  picker.Refresh();
  picker.Handle(PickerInput::kAccept);  // the other copy closed: playable again
  CHECK(picker.Chosen() == 2);
}

TEST(picker_slot_in_use_cant_be_played_or_deleted) {
  Fixture f("picker_in_use", 1);
  SlotLock other;
  CHECK(other.TryLock(f.layout, 2));
  SlotPicker picker = f.Picker(2);
  CHECK(picker.Slots()[1].in_use && !picker.Slots()[0].in_use);
  picker.Handle(PickerInput::kAccept);
  CHECK(!picker.Chosen() && picker.Message() == PickerMessage::kInUse);
  picker.Handle(PickerInput::kDelete);
  CHECK(picker.Screen() == PickerScreen::kList && f.trashed.empty());
  // Taken after the list was read: still refused when played.
  other.Unlock();
  picker.Refresh();
  CHECK(!picker.Slots()[1].in_use);
  SlotLock late;
  CHECK(late.TryLock(f.layout, 2));
  picker.Play();
  CHECK(!picker.Chosen() && picker.Slots()[1].in_use);
  late.Unlock();
  picker.Play();
  CHECK(picker.Chosen() == 2);
}

TEST(picker_rename_by_keyboard_and_pad) {
  Fixture f("picker_rename", 1);
  SlotPicker picker = f.Picker(1);
  picker.Handle(PickerInput::kRename);
  CHECK(picker.Screen() == PickerScreen::kRename && picker.RenameText().empty());
  picker.RenameText() = "  Main run ";  // typed
  picker.TypedRename();
  picker.Handle(PickerInput::kAccept);
  CHECK(picker.Slots()[0].name == "Main run");
  CHECK(SlotMetadata::Load(f.layout.MetadataFile()).names.at(1) == "Main run");

  // The pad: up on the end adds an A, up again makes it B, X removes it.
  picker.SetCursor(1);
  picker.Handle(PickerInput::kRename);
  picker.Handle(PickerInput::kUp);
  picker.Handle(PickerInput::kUp);
  CHECK(picker.RenameText() == "B" && picker.RenameCursor() == 0);
  picker.Handle(PickerInput::kRight);
  picker.Handle(PickerInput::kDown);  // a new letter from the end of the list
  CHECK(picker.RenameText() == "B" + std::string(1, SlotPicker::kPadLetters.back()));
  picker.Handle(PickerInput::kDown);
  CHECK(picker.RenameText().back() == SlotPicker::kPadLetters[SlotPicker::kPadLetters.size() - 2]);
  picker.Handle(PickerInput::kErase);
  CHECK(picker.RenameText() == "B");
  picker.Handle(PickerInput::kLeft);
  picker.Handle(PickerInput::kDown);  // A, wrapping the other way from B
  CHECK(picker.RenameText() == "A");
  picker.Handle(PickerInput::kAccept);
  CHECK(picker.Slots()[1].name == "A");

  // B cancels; an empty name goes back to the default.
  picker.Handle(PickerInput::kRename);
  picker.RenameText() = "Nope";
  picker.Handle(PickerInput::kBack);
  CHECK(picker.Slots()[1].name == "A");
  picker.Handle(PickerInput::kRename);
  picker.RenameText() = "   ";
  picker.Handle(PickerInput::kAccept);
  CHECK(picker.Slots()[1].name.empty());
  CHECK(!SlotMetadata::Load(f.layout.MetadataFile()).names.contains(2));
  // Renaming never touches a save.
  CHECK(test::ReadBytes(f.layout.Root(2) / kSave) == FakeSave(2));
}

TEST(picker_quit_and_names_from_metadata) {
  Fixture f("picker_quit", 1);
  SlotMetadata metadata;
  metadata.names[2] = "Hard";
  SlotPicker picker = f.Picker(1, metadata);
  CHECK(picker.Slots()[1].name == "Hard" && picker.Slots()[0].name.empty());
  CHECK(picker.Slots()[0].progress.state == SlotState::kSaved);
  picker.Handle(PickerInput::kQuit);
  CHECK(picker.QuitRequested() && !picker.Chosen());
}

TEST(picker_pad_buttons_and_repeat) {
  using P = PickerPad;
  PickerPad pad;
  auto inputs = pad.Update(PickerScreen::kList, P::kA | P::kY, P::kA | P::kY, 0, 0, 0.0);
  CHECK((inputs == std::vector<PickerInput>{PickerInput::kAccept, PickerInput::kRename}));
  CHECK(pad.Update(PickerScreen::kList, P::kX, 0, 0, 0, 0.1) == std::vector<PickerInput>{PickerInput::kDelete});
  CHECK(pad.Update(PickerScreen::kRename, P::kX, 0, 0, 0, 0.2) == std::vector<PickerInput>{PickerInput::kErase});
  CHECK(pad.Update(PickerScreen::kConfirmDelete, P::kX, 0, 0, 0, 0.3).empty());  // X never answers Yes
  CHECK(pad.Update(PickerScreen::kList, P::kBack, 0, 0, 0, 0.4) == std::vector<PickerInput>{PickerInput::kQuit});
  CHECK(pad.Update(PickerScreen::kRename, P::kBack, 0, 0, 0, 0.5) == std::vector<PickerInput>{PickerInput::kBack});
  CHECK(pad.Update(PickerScreen::kList, P::kY, 0, 0, 0, 0.6).empty() == false);
  CHECK(pad.Update(PickerScreen::kRename, P::kY, 0, 0, 0, 0.7).empty());

  // A D-pad tap released before the frame still moves once.
  PickerPad taps;
  CHECK(taps.Update(PickerScreen::kList, P::kDown, 0, 0, 0, 1.0) == std::vector<PickerInput>{PickerInput::kDown});
  CHECK(taps.Update(PickerScreen::kList, 0, 0, 0, 0, 1.1).empty());
  // Held: once, then after the delay, then every interval.
  PickerPad hold;
  CHECK(hold.Update(PickerScreen::kList, P::kDown, P::kDown, 0, 0, 2.0).size() == 1);
  CHECK(hold.Update(PickerScreen::kList, 0, P::kDown, 0, 0, 2.2).empty());
  CHECK(hold.Update(PickerScreen::kList, 0, P::kDown, 0, 0, 2.41).size() == 1);
  CHECK(hold.Update(PickerScreen::kList, 0, P::kDown, 0, 0, 2.45).empty());
  CHECK(hold.Update(PickerScreen::kList, 0, P::kDown, 0, 0, 2.55).size() == 1);
  // The stick past half way is a direction; a small push isn't.
  PickerPad stick;
  CHECK(stick.Update(PickerScreen::kList, 0, 0, 0, 5000, 3.0).empty());
  CHECK(stick.Update(PickerScreen::kList, 0, 0, 0, 30000, 3.1) == std::vector<PickerInput>{PickerInput::kUp});
  CHECK(stick.Update(PickerScreen::kList, 0, 0, 0, 30000, 3.2).empty());
  CHECK(stick.Update(PickerScreen::kList, 0, 0, 0, 0, 3.3).empty());
  CHECK(stick.Update(PickerScreen::kList, 0, 0, -30000, 0, 3.4) == std::vector<PickerInput>{PickerInput::kLeft});
}

TEST(picker_pad_never_carries_a_direction_into_the_question) {
  using P = PickerPad;
  PickerPad pad;
  // Scrolling down the list, X pressed while down is still held.
  CHECK(pad.Update(PickerScreen::kList, P::kDown, P::kDown, 0, 0, 0.0).size() == 1);
  auto inputs = pad.Update(PickerScreen::kList, P::kX, P::kDown | P::kX, 0, 0, 0.1);
  CHECK(inputs == std::vector<PickerInput>{PickerInput::kDelete});
  // Now on the question, down still held: no repeat flips it to Yes, however long.
  for (double t = 0.2; t < 3.0; t += 0.1) CHECK(pad.Update(PickerScreen::kConfirmDelete, 0, P::kDown, 0, 0, t).empty());
  // Let go, then a new press does move.
  CHECK(pad.Update(PickerScreen::kConfirmDelete, 0, 0, 0, 0, 3.1).empty());
  CHECK(pad.Update(PickerScreen::kConfirmDelete, 0, 0, 30000, 0, 3.2) == std::vector<PickerInput>{PickerInput::kRight});
  // A tap and X in one poll: the tap moves in the list first, X then asks.
  PickerPad both;
  inputs = both.Update(PickerScreen::kList, P::kDown | P::kX, 0, 0, 0, 0.0);
  CHECK((inputs == std::vector<PickerInput>{PickerInput::kDown, PickerInput::kDelete}));
}

TEST(picker_pad_rename_keeps_whole_characters) {
  Fixture f("picker_rename_utf8", 1);
  SlotPicker picker = f.Picker(1);
  picker.Handle(PickerInput::kRename);
  picker.RenameText() = "Caf\xC3\xA9";  // Café, typed
  picker.TypedRename();
  picker.Handle(PickerInput::kLeft);  // onto the é, not half of it
  CHECK(picker.RenameCursor() == 3);
  picker.Handle(PickerInput::kUp);    // the é becomes a pad letter, whole
  CHECK(picker.RenameText() == "Caf ");
  picker.RenameText() = "Caf\xC3\xA9";
  picker.TypedRename();
  picker.Handle(PickerInput::kErase);  // removes the é, not one byte of it
  CHECK(picker.RenameText() == "Caf");
  picker.RenameText() = "Caf\xC3\xA9!";
  picker.TypedRename();
  picker.Handle(PickerInput::kLeft);
  picker.Handle(PickerInput::kLeft);   // onto the é, mid-name
  picker.Handle(PickerInput::kErase);  // the whole é goes, the ! stays
  CHECK(picker.RenameText() == "Caf!");
  picker.RenameText() = "\xC3\xA9t\xC3\xA9";
  picker.TypedRename();
  picker.Handle(PickerInput::kAccept);
  CHECK(picker.Slots()[0].name == "\xC3\xA9t\xC3\xA9");
  CHECK(SlotMetadata::Load(f.layout.MetadataFile()).names.at(1) == "\xC3\xA9t\xC3\xA9");
}
