// eatlead launcher tests - save slots (core/save_slots.h). The saves here are made up: the right
// size, with a level's map id where the game writes it. No game data.

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iterator>
#include <thread>

#include "core/install_job.h"
#include "core/install_state.h"
#include "core/save_slots.h"
#include "core/uninstall.h"
#include "fixtures.h"

using namespace eatlead::launcher;

namespace {

constexpr char kProfileFolder[] = "B13EBABEBABEBABE/445007EB/00000001/Eat Lead/Profile1";

/** A checkpoint save of the game's size, in the given level. */
std::vector<uint8_t> FakeSave(uint64_t map_id, uint32_t seed = 1) {
  std::vector<uint8_t> bytes = test::Pattern(kSaveFileSize, seed);
  const uint8_t header[] = {0x00, 0x01, 0xBD, 0x17};
  std::copy(std::begin(header), std::end(header), bytes.begin());
  for (int i = 0; i < 8; ++i) bytes[8 + i] = static_cast<uint8_t>(map_id >> (56 - i * 8));
  return bytes;
}

/** A user folder the way the game leaves it: profile, header, and a save unless save is empty. */
void WriteGameFolder(const fs::path& root, const std::vector<uint8_t>& save, uint32_t seed = 1) {
  test::WriteBytes(root / kProfileFolder / "Profile1", test::Pattern(4100, seed + 100));
  test::WriteBytes(root / "B13EBABEBABEBABE/445007EB/Headers/00000001/Eat Lead.header", test::Pattern(64, seed + 200));
  if (!save.empty()) test::WriteBytes(root / kProfileFolder / "Save1.sav", save);
}

SlotLayout LayoutIn(const std::string& name) { return SlotLayout{test::TempDir(name)}; }

/** A trash that records what it was given and moves it, like MoveToTrash does off Windows. */
struct RecordingTrash {
  std::vector<fs::path> given;
  TrashFunction Function() {
    return [this](const std::vector<fs::path>& paths, const fs::path& deleted) -> std::expected<void, std::string> {
      given.insert(given.end(), paths.begin(), paths.end());
      return MoveToTrash(paths, deleted);
    };
  }
};

constexpr uint64_t kLevel1 = 0x342BE9DB1B25FC10ull;
constexpr uint64_t kLevel4 = 0xAB3C8AD81F82DF5Bull;

}  // namespace

TEST(slots_layout_keeps_slot_one_where_saves_always_were) {
  LauncherPaths paths;
  paths.config_root = test::TempDir("slots_layout");
  const SlotLayout layout{paths.config_root};
  // Slot 1 is exactly the user folder of every earlier version: nothing moves.
  CHECK(layout.Root(1) == paths.UserRoot());
  CHECK(layout.Root(2) == paths.config_root / "user-slots" / "2");
  // A sibling, not a child: nothing that walks user\ walks into another slot.
  CHECK(layout.Root(2).parent_path().parent_path() == paths.config_root);
}

TEST(slots_parse_numbers) {
  CHECK(ParseSlotNumber("2") == 2);
  CHECK(ParseSlotNumber("99") == 99);
  CHECK(!ParseSlotNumber("0"));
  CHECK(!ParseSlotNumber("02"));
  CHECK(!ParseSlotNumber("100"));
  CHECK(!ParseSlotNumber("-1"));
  CHECK(!ParseSlotNumber("2a"));
  CHECK(!ParseSlotNumber(""));
}

TEST(slots_list_only_real_slot_folders) {
  const SlotLayout layout = LayoutIn("slots_list");
  CHECK(ListSlots(layout) == std::vector<int>{1});  // No folders at all: still slot 1.
  fs::create_directories(layout.Root(3));
  fs::create_directories(layout.Root(2));
  fs::create_directories(layout.SlotsFolder() / "notes");
  fs::create_directories(layout.SlotsFolder() / "07");
  test::WriteBytes(layout.SlotsFolder() / "4", test::Pattern(3, 1));  // a file, not a slot
  CHECK((ListSlots(layout) == std::vector<int>{1, 2, 3}));
  CHECK(SlotExists(layout, 1) && SlotExists(layout, 3) && !SlotExists(layout, 4));
}

TEST(slots_clean_names) {
  CHECK(CleanSlotName("  Main run  ") == "Main run");
  CHECK(CleanSlotName("a\tb\nc") == "abc");
  CHECK(CleanSlotName("   ").empty());
  CHECK(CleanSlotName(std::string(40, 'x')).size() == kMaxSlotNameBytes);
  // Cut on a character boundary: 31 x then a two-byte é must not leave half of it.
  const std::string name = CleanSlotName(std::string(31, 'x') + "\xC3\xA9" + "y");
  CHECK(name == std::string(31, 'x'));
  // Broken UTF-8 (half a character) is dropped, so slots.toml always stays readable.
  CHECK(CleanSlotName("ab\xC3") == "ab");
  CHECK(CleanSlotName("a\xA9" "b\xC3\xA9") == "ab\xC3\xA9");
  // Overlong, surrogate and past-U+10FFFF forms go; the real characters either side of them stay.
  CHECK(CleanSlotName("a\xE0\x80\xAF" "b") == "ab");
  CHECK(CleanSlotName("a\xED\xA0\x80" "b") == "ab");
  CHECK(CleanSlotName("a\xF4\x90\x80\x80" "b") == "ab");
  CHECK(CleanSlotName("\xE2\x82\xAC\xED\x9F\xBF\xF0\x9F\x8E\xAE") == "\xE2\x82\xAC\xED\x9F\xBF\xF0\x9F\x8E\xAE");
}

TEST(slots_metadata_round_trip_and_damage) {
  const SlotLayout layout = LayoutIn("slots_metadata");
  std::string warning;
  SlotMetadata missing = SlotMetadata::Load(layout.MetadataFile(), &warning);
  CHECK(missing.last == 1 && missing.names.empty() && warning.empty());

  SlotMetadata metadata;
  metadata.last = 3;
  metadata.names[1] = "Main run";
  metadata.names[3] = "Hard \"mode\"";
  CHECK(metadata.Save(layout.MetadataFile()).has_value());
  const SlotMetadata loaded = SlotMetadata::Load(layout.MetadataFile(), &warning);
  CHECK(warning.empty());
  CHECK(loaded.last == 3 && loaded.names.size() == 2 && loaded.names.at(3) == "Hard \"mode\"");
  // Written atomically: no temporary file is left next to it.
  int files = 0;
  for ([[maybe_unused]] const auto& entry : fs::directory_iterator(layout.config_root)) ++files;
  CHECK(files == 1);

  // A damaged file is the defaults, with a warning, never a crash or a slot that doesn't exist.
  test::WriteBytes(layout.MetadataFile(), {'l', 'a', 's', 't', ' ', '=', ' ', '[', '\n'});
  const SlotMetadata damaged = SlotMetadata::Load(layout.MetadataFile(), &warning);
  CHECK(damaged.last == 1 && damaged.names.empty() && !warning.empty());
  // Out-of-range values are ignored.
  const std::string odd = "last = 500\n[names]\n\"0\" = \"zero\"\n\"2\" = \"two\"\n\"x\" = \"ex\"\n\"3\" = 7\n";
  test::WriteBytes(layout.MetadataFile(), std::vector<uint8_t>(odd.begin(), odd.end()));
  const SlotMetadata clamped = SlotMetadata::Load(layout.MetadataFile());
  CHECK(clamped.last == 1 && clamped.names.size() == 1 && clamped.names.at(2) == "two");
}

TEST(slots_progress_reads_the_save) {
  const SlotLayout layout = LayoutIn("slots_progress");
  CHECK(ReadProgress(layout.Root(1)).state == SlotState::kEmpty);  // no folder at all

  WriteGameFolder(layout.Root(1), {});
  CHECK(ReadProgress(layout.Root(1)).state == SlotState::kStarted);  // profile, no checkpoint
  CHECK(ReadProgress(layout.Root(1)).last_played.has_value());

  test::WriteBytes(layout.Root(1) / kProfileFolder / "Save1.sav", FakeSave(kLevel4));
  SlotProgress progress = ReadProgress(layout.Root(1));
  CHECK(progress.state == SlotState::kSaved && progress.chapter == 4 && !progress.damaged);
  CHECK(progress.last_played.has_value());
  // About now: the file's own time, in the system clock.
  const auto age = std::chrono::system_clock::now() - *progress.last_played;
  CHECK(age < std::chrono::minutes(5) && age > -std::chrono::minutes(5));

  // A level the table doesn't know: saved, no chapter.
  test::WriteBytes(layout.Root(1) / kProfileFolder / "Save1.sav", FakeSave(0x1122334455667788ull));
  progress = ReadProgress(layout.Root(1));
  CHECK(progress.state == SlotState::kSaved && !progress.chapter);
  // Cut short: damaged, still a save.
  test::WriteBytes(layout.Root(1) / kProfileFolder / "Save1.sav", test::Pattern(100, 3));
  progress = ReadProgress(layout.Root(1));
  CHECK(progress.state == SlotState::kSaved && progress.damaged && !progress.chapter);
  // An empty save file is no save (the profile still is a started game).
  test::WriteBytes(layout.Root(1) / kProfileFolder / "Save1.sav", {});
  CHECK(ReadProgress(layout.Root(1)).state == SlotState::kStarted);
  // The game's header and no level yet (map id 0: the storage check on the main menu writes it):
  // started, nothing to continue (wincheck 2026-12-11). Its time is still shown.
  test::WriteBytes(layout.Root(1) / kProfileFolder / "Save1.sav", FakeSave(0));
  progress = ReadProgress(layout.Root(1));
  CHECK(progress.state == SlotState::kStarted && !progress.chapter && !progress.damaged);
  CHECK(progress.last_played.has_value());
  // Zeros without the header aren't that: still a save, as before.
  test::WriteBytes(layout.Root(1) / kProfileFolder / "Save1.sav", std::vector<uint8_t>(kSaveFileSize, 0));
  CHECK(ReadProgress(layout.Root(1)).state == SlotState::kSaved);
}

TEST(slots_windows_delete_result) {
  CHECK(ShellDeleteResult(0, false).has_value());
  // The player's No to "delete permanently?": a choice, not a failure.
  const auto cancelled = [](int code, bool aborted) {
    const auto result = ShellDeleteResult(code, aborted);
    return !result && result.error() == kTrashCancelled;
  };
  CHECK(cancelled(0x4C7, false));
  CHECK(cancelled(0x75, false));
  CHECK(cancelled(0, true));
  // Anything else is still an error, with its code.
  const auto failed = ShellDeleteResult(0x7C, false);
  CHECK(!failed && failed.error() != kTrashCancelled && failed.error().find("0x7c") != std::string::npos);
}

TEST(slots_chapter_table) {
  CHECK(ChapterOfMap(kLevel1) == 1);
  CHECK(ChapterOfMap(0x3E7ADF58B645E78Eull) == 1);  // the intro map, before level 1
  CHECK(ChapterOfMap(0x855873637D516443ull) == 8);
  CHECK(!ChapterOfMap(0xCE314EA5F3F1F99Eull));  // the front end is no chapter
}

TEST(slots_new_slot_is_empty_and_never_reuses_a_folder) {
  const SlotLayout layout = LayoutIn("slots_new");
  WriteGameFolder(layout.Root(1), FakeSave(kLevel1));
  auto created = CreateSlot(layout);
  CHECK(created && *created == 2);
  CHECK(fs::is_empty(layout.Root(2)));
  CHECK(ReadProgress(layout.Root(2)).state == SlotState::kEmpty);  // the game will show New
  // Numbers go up; a gap left by a deleted slot is used again, as an empty folder.
  CHECK(CreateSlot(layout) == 3);
  fs::remove(layout.Root(2));
  CHECK(CreateSlot(layout) == 2);
  CHECK(fs::is_empty(layout.Root(2)));

  // Something already at the next number that isn't a slot: a link to slot 1, a stray file. The new
  // slot goes past it instead of starting with slot 1's profile.
  fs::create_directory_symlink(layout.Root(1), layout.Root(4));
  test::WriteBytes(layout.Root(5), test::Pattern(3, 1));
  CHECK(!SlotExists(layout, 4));
  auto next = CreateSlot(layout);
  CHECK(next && *next == 6);
  CHECK(fs::is_empty(layout.Root(6)));
  CHECK(fs::exists(layout.Root(1) / kProfileFolder / "Save1.sav"));
}

TEST(slots_lock_keeps_a_second_copy_out) {
  const SlotLayout layout = LayoutIn("slots_lock");
  {
    SlotLock first;
    CHECK(first.TryLock(layout, 2) && first.Held());
    CHECK(SlotInUse(layout, 2));
    CHECK(!SlotInUse(layout, 1));
    SlotLock second;
    const auto started = std::chrono::steady_clock::now();
    CHECK(!second.TryLock(layout, 2, std::chrono::milliseconds(300)));
    CHECK(std::chrono::steady_clock::now() - started >= std::chrono::milliseconds(250));  // it waited
  }
  CHECK(!SlotInUse(layout, 2));  // released with its owner
  // A restart waits for the closing copy to let go.
  auto first = std::make_unique<SlotLock>();
  CHECK(first->TryLock(layout, 3));
  std::thread release([&first] {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    first.reset();
  });
  SlotLock waiter;
  CHECK(waiter.TryLock(layout, 3, std::chrono::seconds(5)));
  release.join();
}

TEST(slots_lock_that_cant_be_made_doesnt_block_the_save) {
  // A config folder the lock file can't be created in: playing must still work.
  const SlotLayout layout = LayoutIn("slots_lock_readonly");
  test::WriteBytes(layout.config_root / "slot-locks", test::Pattern(3, 1));  // a file where the folder goes
  SlotLock lock;
  CHECK(lock.TryLock(layout, 1));
  CHECK(!SlotInUse(layout, 1));
}

TEST(slots_delete_moves_a_slot_folder_away) {
  const SlotLayout layout = LayoutIn("slots_delete");
  WriteGameFolder(layout.Root(1), FakeSave(kLevel1));
  fs::create_directories(layout.Root(2));
  WriteGameFolder(layout.Root(2), FakeSave(kLevel4, 2), 2);
  test::WriteBytes(layout.Root(2) / "achievements" / "445007EB.toml", test::Pattern(10, 1));
  SlotMetadata metadata;
  metadata.names[2] = "Second";
  metadata.last = 2;
  RecordingTrash trash;
  CHECK(DeleteSlot(layout, 2, metadata, trash.Function()).has_value());
  CHECK(trash.given == std::vector<fs::path>{layout.Root(2)});
  CHECK(!fs::exists(layout.Root(2)));
  CHECK(ListSlots(layout) == std::vector<int>{1});
  CHECK(metadata.names.empty() && metadata.last == 1);
  // Moved, not deleted: the save is still there to get back.
  bool kept = false;
  for (const auto& entry : fs::recursive_directory_iterator(layout.DeletedFolder())) {
    kept = kept || (entry.path().filename() == "Save1.sav" && test::ReadBytes(entry.path()) == FakeSave(kLevel4, 2));
  }
  CHECK(kept);
  // Slot 1 untouched, byte for byte.
  CHECK(test::ReadBytes(layout.Root(1) / kProfileFolder / "Save1.sav") == FakeSave(kLevel1));
}

TEST(slots_delete_slot_one_clears_it_and_keeps_the_folder) {
  const SlotLayout layout = LayoutIn("slots_delete_one");
  WriteGameFolder(layout.Root(1), FakeSave(kLevel1));
  test::WriteBytes(layout.Root(1) / "achievements" / "445007EB.toml", test::Pattern(10, 1));
  test::WriteBytes(layout.Root(1) / "console_history.txt", test::Pattern(10, 2));
  test::WriteBytes(layout.Root(1) / "cache" / "shaders.bin", test::Pattern(10, 3));  // portable mode
  fs::create_directories(layout.Root(2));
  WriteGameFolder(layout.Root(2), FakeSave(kLevel4, 2), 2);
  SlotMetadata metadata;
  RecordingTrash trash;
  CHECK(DeleteSlot(layout, 1, metadata, trash.Function()).has_value());
  // Only the game's folder and the achievements went; user\ and everything else in it stay.
  CHECK(fs::is_directory(layout.Root(1)));
  CHECK(ReadProgress(layout.Root(1)).state == SlotState::kEmpty);
  CHECK(!fs::exists(layout.Root(1) / "achievements"));
  CHECK(fs::exists(layout.Root(1) / "console_history.txt"));
  CHECK(fs::exists(layout.Root(1) / "cache" / "shaders.bin"));
  for (const fs::path& path : trash.given) CHECK(path != layout.Root(1) && path != layout.config_root);
  // The other slot is untouched.
  CHECK(test::ReadBytes(layout.Root(2) / kProfileFolder / "Save1.sav") == FakeSave(kLevel4, 2));
}

TEST(slots_delete_refuses_a_slot_in_use_and_links) {
  const SlotLayout layout = LayoutIn("slots_delete_refused");
  fs::create_directories(layout.Root(2));
  WriteGameFolder(layout.Root(2), FakeSave(kLevel4));
  SlotMetadata metadata;
  RecordingTrash trash;
  {
    SlotLock playing;
    CHECK(playing.TryLock(layout, 2));
    auto refused = DeleteSlot(layout, 2, metadata, trash.Function());
    CHECK(!refused.has_value());
    CHECK(trash.given.empty() && fs::exists(layout.Root(2) / kProfileFolder / "Save1.sav"));
  }
  // A link in place of a slot folder is never followed: what it points at stays.
  WriteGameFolder(layout.Root(1), FakeSave(kLevel1));
  fs::create_directory_symlink(layout.Root(1), layout.Root(3));
  CHECK(SlotDataToDelete(layout, 3).empty());
  CHECK(!DeleteSlot(layout, 3, metadata, trash.Function()).has_value());
  CHECK(trash.given.empty());
  CHECK(fs::exists(layout.Root(1) / kProfileFolder / "Save1.sav"));
  // A failing trash leaves everything where it was.
  const TrashFunction failing = [](const std::vector<fs::path>&, const fs::path&) -> std::expected<void, std::string> {
    return std::unexpected(std::string("cancelled"));
  };
  metadata.names[2] = "Kept";
  CHECK(!DeleteSlot(layout, 2, metadata, failing).has_value());
  CHECK(fs::exists(layout.Root(2) / kProfileFolder / "Save1.sav") && metadata.names.at(2) == "Kept");
}

TEST(slots_start_slot_and_when_to_ask) {
  const SlotLayout layout = LayoutIn("slots_start");
  SlotMetadata metadata;
  CHECK(ChooseStartSlot(layout, std::nullopt, metadata).slot == 1);
  fs::create_directories(layout.Root(2));
  metadata.last = 2;
  SlotStart start = ChooseStartSlot(layout, std::nullopt, metadata);
  CHECK(start.slot == 2 && !start.from_restart);
  start = ChooseStartSlot(layout, std::string("1"), metadata);
  CHECK(start.slot == 1 && start.from_restart);
  // A restart naming a slot that is gone (or nonsense) falls back to the last one played.
  start = ChooseStartSlot(layout, std::string("7"), metadata);
  CHECK(start.slot == 2 && !start.from_restart);
  start = ChooseStartSlot(layout, std::string("../user"), metadata);
  CHECK(start.slot == 2 && !start.from_restart);
  metadata.last = 9;
  CHECK(ChooseStartSlot(layout, std::nullopt, metadata).slot == 1);

  // One slot, nobody asked: nothing new for a player who never made a second slot.
  CHECK(!ShouldShowPicker(1, false, false, false));
  CHECK(ShouldShowPicker(2, false, false, false));
  CHECK(ShouldShowPicker(1, true, false, false));
  // A restart (an update, a settings change) keeps its slot without asking again...
  CHECK(!ShouldShowPicker(3, false, true, false));
  // ...unless the player asked to switch, or another copy has the slot.
  CHECK(ShouldShowPicker(3, true, true, false));
  CHECK(ShouldShowPicker(1, false, true, true));
}

TEST(slots_environment_round_trip) {
  SetSlotEnvironment(4);
  CHECK(SlotEnvironment() == std::string("4"));
  SetSlotEnvironment(1);
  CHECK(SlotEnvironment() == std::string("1"));
}

TEST(slots_backups_rotate_only_new_saves) {
  const SlotLayout layout = LayoutIn("slots_backups");
  const fs::path root = layout.Root(1);
  const fs::path backups = root / "save-backups";
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kNoSave);
  WriteGameFolder(root, {});
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kNoSave);  // a profile, no checkpoint yet

  const fs::path save = root / kProfileFolder / "Save1.sav";
  for (uint32_t seed = 1; seed <= 4; ++seed) {
    test::WriteBytes(save, FakeSave(kLevel1, seed));
    CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kRotated);
    // Starting again without playing keeps the older backups.
    CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kSame);
  }
  const fs::path in_backup = fs::path(kProfileFolder) / "Save1.sav";
  CHECK(test::ReadBytes(backups / "1" / in_backup) == FakeSave(kLevel1, 4));
  CHECK(test::ReadBytes(backups / "2" / in_backup) == FakeSave(kLevel1, 3));
  CHECK(test::ReadBytes(backups / "3" / in_backup) == FakeSave(kLevel1, 2));
  CHECK(!fs::exists(backups / "4"));
  // The profile and header come along, so a backup folder put back is a whole save.
  CHECK(fs::exists(backups / "1" / kProfileFolder / "Profile1"));
  CHECK(fs::exists(backups / "1" / "B13EBABEBABEBABE/445007EB/Headers/00000001/Eat Lead.header"));
  // The live save is only read.
  CHECK(test::ReadBytes(save) == FakeSave(kLevel1, 4));
  // The backups aren't a profile the game or the picker would read as a save.
  CHECK(GameSaveFolders(root).size() == 1);

  // A save cut short by a crash isn't backed up: the good backups stay as they were.
  test::WriteBytes(save, test::Pattern(1000, 9));
  const BackupResult cut = RotateSaveBackups(root);
  CHECK(cut.outcome == BackupOutcome::kDamaged);
  CHECK(cut.detail.find("is 1000 bytes, not 316388") != std::string::npos);  // the log says why
  CHECK(test::ReadBytes(backups / "1" / in_backup) == FakeSave(kLevel1, 4));
  CHECK(test::ReadBytes(backups / "3" / in_backup) == FakeSave(kLevel1, 2));

  // A staging folder left by a crash mid-rotation is cleared on the next one.
  test::WriteBytes(backups / "new" / "stray.bin", test::Pattern(5, 1));
  test::WriteBytes(save, FakeSave(kLevel4, 5));
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kRotated);
  CHECK(!fs::exists(backups / "new") && !fs::exists(backups / "1" / "stray.bin"));
  CHECK(test::ReadBytes(backups / "1" / in_backup) == FakeSave(kLevel4, 5));
  CHECK(test::ReadBytes(backups / "2" / in_backup) == FakeSave(kLevel1, 4));
}

TEST(slots_backups_refuse_a_right_size_save_that_isnt_one) {
  // A power cut can keep a file's new size and lose its data: the size alone isn't enough.
  const SlotLayout layout = LayoutIn("slots_backups_garbage");
  const fs::path root = layout.Root(1);
  const fs::path backups = root / "save-backups";
  const fs::path save = root / kProfileFolder / "Save1.sav";
  const fs::path profile = root / kProfileFolder / "Profile1";
  const fs::path in_backup = fs::path(kProfileFolder) / "Save1.sav";
  WriteGameFolder(root, FakeSave(kLevel1, 1));
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kRotated);
  // The intro map counts as chapter 1, so a save made there is backed up.
  test::WriteBytes(save, FakeSave(0x3E7ADF58B645E78Eull, 2));
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kRotated);

  for (uint32_t seed = 3; seed <= 6; ++seed) {
    test::WriteBytes(save, test::Pattern(kSaveFileSize, seed));  // the right size, garbage in it
    const BackupResult garbage = RotateSaveBackups(root);
    CHECK(garbage.outcome == BackupOutcome::kDamaged);
    CHECK(garbage.detail.find("isn't a save") != std::string::npos);
  }
  test::WriteBytes(save, std::vector<uint8_t>(kSaveFileSize, 0));  // zeros
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kDamaged);
  // The game's header but a map that isn't a level: garbage after the first bytes.
  test::WriteBytes(save, FakeSave(0x1122334455667788ull, 9));
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kDamaged);
  // A known level without the header.
  std::vector<uint8_t> headless = FakeSave(kLevel4, 10);
  headless[2] = 0;
  test::WriteBytes(save, headless);
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kDamaged);
  CHECK(test::ReadBytes(backups / "1" / in_backup) == FakeSave(0x3E7ADF58B645E78Eull, 2));
  CHECK(test::ReadBytes(backups / "2" / in_backup) == FakeSave(kLevel1, 1));

  // A good save with its profile cut short, emptied, or grown isn't backed up either.
  test::WriteBytes(save, FakeSave(kLevel4, 7));
  for (const size_t size : {size_t{0}, size_t{100}, size_t{4101}}) {
    test::WriteBytes(profile, test::Pattern(size, 8));
    const BackupResult damaged = RotateSaveBackups(root);
    CHECK(damaged.outcome == BackupOutcome::kDamaged);
    CHECK(damaged.detail.find("Profile1") != std::string::npos);
  }
  CHECK(!fs::exists(backups / "3"));
  test::WriteBytes(profile, test::Pattern(kProfileFileSize, 8));
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kRotated);
  CHECK(test::ReadBytes(backups / "1" / in_backup) == FakeSave(kLevel4, 7));
  CHECK(test::ReadBytes(backups / "3" / in_backup) == FakeSave(kLevel1, 1));
  // A new game before its first checkpoint: the game writes the save with no map yet (as in real
  // runs: the header, then mostly zeros). That is a good save, backed up like any other.
  std::vector<uint8_t> fresh(kSaveFileSize, 0);
  fresh[1] = 0x01;
  fresh[2] = 0xBD;
  fresh[3] = 0x17;
  test::WriteBytes(save, fresh);
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kRotated);
  CHECK(test::ReadBytes(backups / "1" / in_backup) == fresh);
  // A profile with no save yet is still nothing to back up, not damage.
  test::WriteBytes(layout.Root(2) / kProfileFolder / "Profile1", test::Pattern(kProfileFileSize, 1));
  CHECK(RotateSaveBackups(layout.Root(2)).outcome == BackupOutcome::kNoSave);
}

TEST(slots_backups_fill_a_gap_without_dropping_one) {
  // Killed between two renames of a rotation: 1 has moved to 2, the new one never reached 1.
  const SlotLayout layout = LayoutIn("slots_backups_gap");
  const fs::path root = layout.Root(1);
  const fs::path backups = root / "save-backups";
  const fs::path save = root / kProfileFolder / "Save1.sav";
  const fs::path in_backup = fs::path(kProfileFolder) / "Save1.sav";
  WriteGameFolder(root, FakeSave(kLevel1, 1));
  for (uint32_t seed = 1; seed <= 3; ++seed) {
    test::WriteBytes(save, FakeSave(kLevel1, seed));
    CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kRotated);
  }
  fs::remove_all(backups / "3");
  fs::rename(backups / "2", backups / "3");
  fs::rename(backups / "1", backups / "2");  // 1 missing, 2 = save 3, 3 = save 2; save 1 is gone already
  test::WriteBytes(save, FakeSave(kLevel1, 4));
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kRotated);
  CHECK(test::ReadBytes(backups / "1" / in_backup) == FakeSave(kLevel1, 4));
  CHECK(test::ReadBytes(backups / "2" / in_backup) == FakeSave(kLevel1, 3));
  CHECK(test::ReadBytes(backups / "3" / in_backup) == FakeSave(kLevel1, 2));

  // A gap in the middle: only the backups above it move.
  fs::remove_all(backups / "2");
  test::WriteBytes(save, FakeSave(kLevel1, 5));
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kRotated);
  CHECK(test::ReadBytes(backups / "1" / in_backup) == FakeSave(kLevel1, 5));
  CHECK(test::ReadBytes(backups / "2" / in_backup) == FakeSave(kLevel1, 4));
  CHECK(test::ReadBytes(backups / "3" / in_backup) == FakeSave(kLevel1, 2));
  CHECK(!fs::exists(backups / "4"));
}

/** Every kept copy in before-damage, oldest first. */
std::vector<fs::path> KeptCopiesIn(const fs::path& root) {
  std::vector<fs::path> copies;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(BeforeDamageFolder(root), ec)) {
    if (entry.is_directory()) copies.push_back(entry.path());
  }
  std::sort(copies.begin(), copies.end());
  return copies;
}

TEST(slots_damage_keeps_the_last_good_save_out_of_the_rotation) {
  const SlotLayout layout = LayoutIn("slots_before_damage");
  const fs::path root = layout.Root(1);
  const fs::path backups = root / "save-backups";
  const fs::path save = root / kProfileFolder / "Save1.sav";
  const fs::path in_copy = fs::path(kProfileFolder) / "Save1.sav";
  WriteGameFolder(root, FakeSave(kLevel4, 1));
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kRotated);
  CHECK(!DamageNoticeDue(root));  // nothing kept, nothing to say

  // The save goes bad: backup 1 is copied where the rotation never goes, whole (profile and header too).
  test::WriteBytes(save, test::Pattern(1000, 9));
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kDamaged);
  const KeepResult kept = KeepCopyBeforeDamage(root);
  CHECK(kept.outcome == KeepOutcome::kKept);
  CHECK(kept.folder.parent_path() == BeforeDamageFolder(root));
  CHECK(test::ReadBytes(kept.folder / in_copy) == FakeSave(kLevel4, 1));
  CHECK(fs::exists(kept.folder / kProfileFolder / "Profile1"));
  CHECK(fs::exists(kept.folder / "B13EBABEBABEBABE/445007EB/Headers/00000001/Eat Lead.header"));
  CHECK(GameSaveFolders(root).size() == 1);  // not a profile the game would read

  // The player is told until they dismiss it, then not again for that copy.
  CHECK(DamageNoticeDue(root) == kept.folder);
  CHECK(DamageNoticeDue(root) == kept.folder);
  CHECK(DismissDamageNotice(root).has_value());
  CHECK(!DamageNoticeDue(root));

  // Still damaged at the next starts (or wrongly thought so): no second copy, no notice again.
  for (int start = 0; start < 3; ++start) {
    CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kDamaged);
    const KeepResult again = KeepCopyBeforeDamage(root);
    CHECK(again.outcome == KeepOutcome::kAlreadyKept);
    CHECK(again.folder == kept.folder);
    CHECK(!DamageNoticeDue(root));
  }
  CHECK(KeptCopiesIn(root).size() == 1);

  // The player starts over and saves for many starts: the rotation pushes the old run out of 1 to 3,
  // never out of before-damage.
  for (uint32_t seed = 2; seed <= 7; ++seed) {
    test::WriteBytes(save, FakeSave(kLevel1, seed));
    CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kRotated);
  }
  CHECK(test::ReadBytes(backups / "3" / in_copy) == FakeSave(kLevel1, 5));
  CHECK(test::ReadBytes(kept.folder / in_copy) == FakeSave(kLevel4, 1));
  CHECK(!DamageNoticeDue(root));

  // The new run goes bad too: its last good save is kept beside the first copy, never over it.
  test::WriteBytes(save, std::vector<uint8_t>(kSaveFileSize, 0));
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kDamaged);
  const KeepResult second = KeepCopyBeforeDamage(root);
  CHECK(second.outcome == KeepOutcome::kKept);
  CHECK(second.folder != kept.folder);
  CHECK(test::ReadBytes(second.folder / in_copy) == FakeSave(kLevel1, 7));
  CHECK(test::ReadBytes(kept.folder / in_copy) == FakeSave(kLevel4, 1));
  CHECK(KeptCopiesIn(root).size() == 2);
  // A new copy: the notice is back, for the new one.
  CHECK(DamageNoticeDue(root) == second.folder);
}

TEST(slots_damage_copy_is_only_ever_a_good_save) {
  const SlotLayout layout = LayoutIn("slots_before_damage_good");
  const fs::path root = layout.Root(1);
  const fs::path backups = root / "save-backups";
  const fs::path save = root / kProfileFolder / "Save1.sav";
  const fs::path in_copy = fs::path(kProfileFolder) / "Save1.sav";
  // Damaged with no backup at all (the first start after the update): nothing to keep, nothing to say.
  WriteGameFolder(root, test::Pattern(1000, 9));
  CHECK(RotateSaveBackups(root).outcome == BackupOutcome::kDamaged);
  CHECK(KeepCopyBeforeDamage(root).outcome == KeepOutcome::kNoGoodBackup);
  CHECK(!fs::exists(BeforeDamageFolder(root)));
  CHECK(!DamageNoticeDue(root));

  // Backup 1 is garbage (backed up before the damage check existed), backup 2 is good: 2 is kept.
  WriteGameFolder(backups / "2", FakeSave(kLevel4, 2));
  WriteGameFolder(backups / "1", test::Pattern(kSaveFileSize, 3));
  const KeepResult kept = KeepCopyBeforeDamage(root);
  CHECK(kept.outcome == KeepOutcome::kKept);
  CHECK(test::ReadBytes(kept.folder / in_copy) == FakeSave(kLevel4, 2));
  // The backups themselves are only read.
  CHECK(test::ReadBytes(backups / "1" / in_copy) == test::Pattern(kSaveFileSize, 3));
  CHECK(test::ReadBytes(backups / "2" / in_copy) == FakeSave(kLevel4, 2));

  // A copy cut short by a crash is cleared next time, and is never offered to the player.
  CHECK(DismissDamageNotice(root).has_value());
  test::WriteBytes(BeforeDamageFolder(root) / "20991231-235959.partial" / "x.bin", test::Pattern(5, 1));
  CHECK(!DamageNoticeDue(root));
  fs::remove_all(backups / "2");
  WriteGameFolder(backups / "1", FakeSave(kLevel1, 4));
  const KeepResult next = KeepCopyBeforeDamage(root);
  CHECK(next.outcome == KeepOutcome::kKept);
  CHECK(!fs::exists(BeforeDamageFolder(root) / "20991231-235959.partial"));
  CHECK(KeptCopiesIn(root).size() == 2);
  CHECK(DamageNoticeDue(root) == next.folder);
  // A notice-seen file naming something else doesn't hide the newest copy.
  test::WriteBytes(BeforeDamageFolder(root) / "notice-seen.txt", std::vector<uint8_t>{'x', '\n'});
  CHECK(DamageNoticeDue(root) == next.folder);
}

TEST(slots_damage_notice_lists_every_copy_seen) {
  const SlotLayout layout = LayoutIn("slots_damage_notice");
  const fs::path root = layout.Root(1);
  const fs::path kept = BeforeDamageFolder(root);
  const auto make = [&](const char* name) { test::WriteBytes(kept / name / "x.bin", test::Pattern(4, 1)); };
  CHECK(IsKeptCopyName("20261211-143000"));
  CHECK(IsKeptCopyName("20261211-143000-2"));
  CHECK(!IsKeptCopyName("20261211-143000.partial"));
  CHECK(!IsKeptCopyName("my old saves"));
  CHECK(!IsKeptCopyName("20261211-1430"));
  CHECK(!IsKeptCopyName("20261211-143000-"));
  CHECK(!IsKeptCopyName("2026121a-143000"));

  // Two damage events, each dismissed. The player then removes the newer copy: the save is fine,
  // and the older copy, already seen, mustn't bring the notice back.
  make("20261201-100000");
  CHECK(DamageNoticeDue(root) == kept / "20261201-100000");
  CHECK(DismissDamageNotice(root).has_value());
  make("20261205-100000");
  CHECK(DamageNoticeDue(root) == kept / "20261205-100000");
  CHECK(DismissDamageNotice(root).has_value());
  CHECK(!DamageNoticeDue(root));
  fs::remove_all(kept / "20261205-100000");
  CHECK(!DamageNoticeDue(root));

  // A folder the player made there is no damage, and doesn't hide a real copy that sorts before it.
  make("my old saves");
  make("zzz");
  CHECK(!DamageNoticeDue(root));
  make("20261207-100000");
  CHECK(DamageNoticeDue(root) == kept / "20261207-100000");
  CHECK(DismissDamageNotice(root).has_value());
  CHECK(!DamageNoticeDue(root));

  // The clock went back: a new copy sorting before every one seen is still news.
  make("20250101-090000");
  CHECK(DamageNoticeDue(root) == kept / "20250101-090000");
  CHECK(DismissDamageNotice(root).has_value());
  CHECK(!DamageNoticeDue(root));
  // Dismissing again doesn't list a copy twice.
  CHECK(DismissDamageNotice(root).has_value());
  const std::vector<uint8_t> seen = test::ReadBytes(kept / "notice-seen.txt");
  const std::string text(seen.begin(), seen.end());
  CHECK(text == "20261201-100000\n20261205-100000\n20261207-100000\n20250101-090000\n");
}

TEST(slots_damage_copy_matches_any_kept_copy_and_needs_a_save) {
  const SlotLayout layout = LayoutIn("slots_damage_match");
  const fs::path root = layout.Root(1);
  const fs::path backups = root / "save-backups";
  const fs::path in_copy = fs::path(kProfileFolder) / "Save1.sav";
  WriteGameFolder(root, test::Pattern(1000, 9));  // damaged
  // A backup with a profile and no save isn't a save to keep: backup 2 is.
  test::WriteBytes(backups / "1" / kProfileFolder / "Profile1", test::Pattern(kProfileFileSize, 1));
  WriteGameFolder(backups / "2", FakeSave(kLevel1, 2));
  const KeepResult first = KeepCopyBeforeDamage(root);
  CHECK(first.outcome == KeepOutcome::kKept);
  CHECK(test::ReadBytes(first.folder / in_copy) == FakeSave(kLevel1, 2));
  // A second, different save kept, then the first comes back as backup 1 and goes bad again: it is
  // already kept, though not as the newest copy.
  for (const char* n : {"1", "2"}) fs::remove_all(backups / n);  // the rotation's, not the kept copies
  WriteGameFolder(backups / "1", FakeSave(kLevel4, 3));
  const KeepResult second = KeepCopyBeforeDamage(root);
  CHECK(second.outcome == KeepOutcome::kKept);
  for (const char* n : {"1", "2"}) fs::remove_all(backups / n);  // the rotation's, not the kept copies
  WriteGameFolder(backups / "1", FakeSave(kLevel1, 2));
  const KeepResult again = KeepCopyBeforeDamage(root);
  CHECK(again.outcome == KeepOutcome::kAlreadyKept);
  CHECK(again.folder == first.folder);
  CHECK(KeptCopiesIn(root).size() == 2);
}

TEST(slots_uninstall_game_files_leave_every_slot) {
  // The uninstaller's "delete the game files" removes only what the wizard copied, even with the
  // game installed inside the config folder, right next to the slots.
  const fs::path root = test::TempDir("slots_uninstall");
  LauncherPaths paths;
  paths.exe_dir = root / "program";
  paths.config_root = root / "config";
  paths.local_root = root / "local";
  const SlotLayout layout{paths.config_root};
  test::FileMap files = test::FakeGame();
  DiscManifest manifest = test::ManifestFor(files);
  const fs::path game = paths.config_root / "game";
  const fs::path image = root / "src" / "game.iso";
  test::WriteBytes(image, test::BuildXiso(files));
  auto source = DiscImageSource::Open(image);
  CHECK(source.has_value());
  InstallPlan plan{source->get(), &manifest, game, InstallMode::kCopy, "s"};
  plan.headroom = 0;
  InstallJob job(plan);
  job.Start();
  while (!job.Finished()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  CHECK(job.State() == JobState::kDone);
  InstallRecord record;
  record.kind = InstallKind::kCopy;
  record.game_path = game;
  CHECK(record.Save(paths.InstallRecord()).has_value());

  WriteGameFolder(layout.Root(1), FakeSave(kLevel1));
  fs::create_directories(layout.Root(2));
  WriteGameFolder(layout.Root(2), FakeSave(kLevel4, 2), 2);
  SlotMetadata metadata;
  metadata.names[2] = "Second";
  CHECK(metadata.Save(layout.MetadataFile()).has_value());
  const DeleteResult result = DeleteInstalledGame(paths, manifest);
  CHECK(result.outcome == DeleteOutcome::kDeleted);
  CHECK(!fs::exists(game / test::FakeGame().begin()->first));
  CHECK(test::ReadBytes(layout.Root(1) / kProfileFolder / "Save1.sav") == FakeSave(kLevel1));
  CHECK(test::ReadBytes(layout.Root(2) / kProfileFolder / "Save1.sav") == FakeSave(kLevel4, 2));
  CHECK(fs::exists(layout.MetadataFile()));
}
