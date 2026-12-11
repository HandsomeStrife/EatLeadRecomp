// eatlead launcher - save slots: several playthroughs, each in a user folder of its own
//
// The game keeps one campaign save per gamer profile, and the port emulates one profile. A slot is
// a whole user folder (app.user_root): slot 1 is the existing user\ folder, where it always was;
// slot n is user-slots\<n>\, a sibling. A new slot is an empty folder, never a copy: the game
// decides New or Continue from its profile file, so a copied profile would show Continue with no
// save behind it. See notes/save-slots.md.
//
// The SDK freezes app.user_root once its modules start, so the slot is set in Configure (the last
// one played, or the one a restart names in EATLEAD_SAVE_SLOT) and picking another one in the
// launcher restarts the program into it. There is no switching while the game runs.

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "file_io.h"

namespace eatlead::launcher {

inline constexpr int kMaxSlots = 99;
inline constexpr size_t kMaxSlotNameBytes = 32;
/** Set by the launcher for the slot in use, so a restart (an update, PC Settings) keeps it. */
inline constexpr const char* kSlotEnvVar = "EATLEAD_SAVE_SLOT";
/** Eat Lead's checkpoint save is always this size (the save worker writes it whole). */
inline constexpr uint64_t kSaveFileSize = 316388;
/** And its profile file (Profile1) this size: 4100 bytes in every one seen. */
inline constexpr uint64_t kProfileFileSize = 4100;
inline constexpr int kChapterCount = 8;
/** Backups kept of a slot's save, newest first: save-backups\1 to \3. */
inline constexpr int kSaveBackups = 3;

/** Where the slots live, all under the config root (%APPDATA%\EatLeadRecomp, or the exe folder). */
struct SlotLayout {
  fs::path config_root;

  /** Slot 1: user\ (the folder from before slots). Slot n: user-slots\<n>\. */
  fs::path Root(int slot) const;
  fs::path SlotsFolder() const { return config_root / "user-slots"; }
  fs::path MetadataFile() const { return config_root / "slots.toml"; }
  fs::path LockFile(int slot) const;
  /** Where a deleted slot goes on systems without a Recycle Bin we can use. */
  fs::path DeletedFolder() const { return config_root / "deleted-slots"; }
};

/** "2" is slot 2. Digits only, no leading zero, 1 to kMaxSlots. */
std::optional<int> ParseSlotNumber(std::string_view text);

/** Slot 1 and every user-slots\<n> folder, in order. */
std::vector<int> ListSlots(const SlotLayout& layout);
bool SlotExists(const SlotLayout& layout, int slot);

/** Trimmed, without control characters, at most kMaxSlotNameBytes (whole UTF-8 characters). */
std::string CleanSlotName(std::string_view name);

/** slots.toml: the names players gave their slots, and the slot played last. The game never reads it. */
struct SlotMetadata {
  std::map<int, std::string> names;
  int last = 1;

  /** A missing file is the defaults. A damaged one is too, with the reason in *warning. */
  static SlotMetadata Load(const fs::path& file, std::string* warning = nullptr);
  /** Written whole to a temporary file and renamed over the old one. */
  std::expected<void, std::string> Save(const fs::path& file) const;
};

enum class SlotState {
  kEmpty,    ///< No profile: the game's first item reads New.
  kStarted,  ///< A profile but no checkpoint save yet.
  kSaved,    ///< A checkpoint save.
};

struct SlotProgress {
  SlotState state = SlotState::kEmpty;
  std::optional<int> chapter;  ///< 1 to kChapterCount, when the save names a known level.
  std::optional<std::chrono::system_clock::time_point> last_played;
  bool damaged = false;  ///< A save of the wrong size (a crash while it was written).
};

/** The chapter (1 to 8) of a level's map id, the id at offset 8 of Save1.sav. */
std::optional<int> ChapterOfMap(uint64_t map_id);
/** The map id in a save's 8 bytes at offset 8. */
uint64_t SaveMapId(const uint8_t* id);
/**
 * Whether a save of the right size is one the game wrote: its header, and a level the game has, or
 * none (0: a new game before its first checkpoint, which the game also saves). Garbage, or zeros
 * kept by a power cut, is neither.
 */
bool LooksLikeGameSave(const std::vector<uint8_t>& bytes);

/**
 * What a slot holds. Only reads. A save with no level yet (map id 0: the game's storage check on the
 * main menu writes one) is kStarted, not kSaved: there is nothing to continue.
 */
SlotProgress ReadProgress(const fs::path& root);

/**
 * The game's folders in a user root: each <profile>\445007EB with its profile folder, for the
 * backups and slot 1's delete. Never the root itself.
 */
std::vector<fs::path> GameSaveFolders(const fs::path& root);

/**
 * Makes a new, empty slot folder with the next free number. Never reuses a folder that already
 * exists, so a new slot can't start with someone else's profile.
 */
std::expected<int, std::string> CreateSlot(const SlotLayout& layout);

/** Held while a slot is played, so a second copy of the game can't use it. */
class SlotLock {
 public:
  SlotLock() = default;
  ~SlotLock() { Unlock(); }
  SlotLock(const SlotLock&) = delete;
  SlotLock& operator=(const SlotLock&) = delete;

  /**
   * Tries to take the slot's lock (the OS drops it if the game crashes). wait: how long to keep
   * trying, for a restart whose old copy may still be closing. False only when another copy holds
   * it: a lock file that can't be made at all doesn't keep the player from their save.
   */
  bool TryLock(const SlotLayout& layout, int slot, std::chrono::milliseconds wait = {});
  bool Held() const { return handle_ != kNone; }
  void Unlock();

 private:
  static constexpr intptr_t kNone = -1;
  intptr_t handle_ = kNone;
};

/** True when another copy of the game holds the slot. */
bool SlotInUse(const SlotLayout& layout, int slot);

/**
 * What deleting a slot removes. Slot n > 1: its whole folder. Slot 1: the game's profile folders,
 * its achievements and its save backups, but never user\ itself (it stays, as an empty slot).
 * Empty when there is nothing. Every path is inside the slot's own folder.
 */
std::vector<fs::path> SlotDataToDelete(const SlotLayout& layout, int slot);

/** Moves paths to the Recycle Bin (Windows) or under deleted_folder. Never deletes outright. */
using TrashFunction =
    std::function<std::expected<void, std::string>(const std::vector<fs::path>& paths, const fs::path& deleted_folder)>;
std::expected<void, std::string> MoveToTrash(const std::vector<fs::path>& paths, const fs::path& deleted_folder);

/** A TrashFunction's error when the player said No to Windows' "delete permanently?": their choice, not a failure. */
inline constexpr std::string_view kTrashCancelled = "cancelled";
/**
 * SHFileOperation's result as a TrashFunction's. ERROR_CANCELLED (0x4C7, the No to "delete
 * permanently?"), DE_OPCANCELLED (0x75) and an aborted operation are kTrashCancelled.
 */
std::expected<void, std::string> ShellDeleteResult(int code, bool aborted);

/**
 * Deletes a slot after the player said yes: refuses a slot another copy is playing, and any path
 * outside the slot's own folder. Its name goes from metadata; when it was the last slot played,
 * slot 1 becomes the last.
 */
std::expected<void, std::string> DeleteSlot(const SlotLayout& layout, int slot, SlotMetadata& metadata,
                                            const TrashFunction& trash);

/** The slot set before the SDK starts. */
struct SlotStart {
  int slot = 1;
  bool from_restart = false;  ///< Named by EATLEAD_SAVE_SLOT: this program restarted itself.
};

/** The slot a restart names, if it still exists, else the last slot played, else slot 1. */
SlotStart ChooseStartSlot(const SlotLayout& layout, const std::optional<std::string>& env_value,
                          const SlotMetadata& metadata);

/**
 * Whether the launcher shows the save picker: when asked to (PC Settings' "Switch save"), when the
 * slot is in use by another copy, or when there is more than one slot, except straight after a
 * restart of this program (it keeps the slot it had).
 */
bool ShouldShowPicker(size_t slot_count, bool asked, bool from_restart, bool slot_in_use);

/** Reads and sets EATLEAD_SAVE_SLOT for this process and the programs it starts. */
std::optional<std::string> SlotEnvironment();
void SetSlotEnvironment(int slot);

enum class BackupOutcome {
  kNoSave,   ///< Nothing to back up.
  kSame,     ///< The newest backup already matches.
  kRotated,  ///< A new backup 1; the older ones moved down.
  kDamaged,  ///< The save or profile looks damaged (wrong size, or no level the game has): not
             ///< backed up, so the good backups stay.
  kFailed,
};

struct BackupResult {
  BackupOutcome outcome = BackupOutcome::kNoSave;
  std::string detail;
};

/**
 * Copies a slot's save folders to <root>\save-backups\1, moving older backups to 2 and 3 and
 * dropping the fourth. Run at start-up, before the game can write. Only reads the save itself.
 * Backups only shift into a gap: one missing (a crash mid-rotation) is filled, never an older one dropped.
 */
BackupResult RotateSaveBackups(const fs::path& root);

/**
 * <root>\save-backups\before-damage: copies of the last good save, kept when the save goes bad. The
 * rotation never touches it, and nothing here removes or replaces a kept copy: once the damaged save
 * is played over, it may be the only copy of that playthrough left.
 */
fs::path BeforeDamageFolder(const fs::path& root);

enum class KeepOutcome {
  kKept,          ///< A new copy in before-damage\<date>.
  kAlreadyKept,   ///< That same save is already kept (the save is still damaged, or went bad again).
  kNoGoodBackup,  ///< No backup is a good save: nothing to keep.
  kFailed,
};

struct KeepResult {
  KeepOutcome outcome = KeepOutcome::kNoGoodBackup;
  fs::path folder;  ///< The kept copy, for kKept and kAlreadyKept.
  std::string detail;
};

/**
 * When RotateSaveBackups finds the save damaged: copies the newest backup that is a good save to
 * before-damage\<date>, unless an identical copy is already kept. Only reads the backups.
 */
KeepResult KeepCopyBeforeDamage(const fs::path& root);

/** Whether a folder name in before-damage is one KeepCopyBeforeDamage made: yyyymmdd-hhmmss[-n]. */
bool IsKeptCopyName(std::string_view name);
/**
 * A kept copy the player hasn't been told about (the newest by name, if several), or nothing. Only
 * folders named like the launcher's copies count, and every one dismissed is listed in
 * before-damage\notice-seen.txt, so a save that stays damaged (no new copy), a copy the player
 * removed, or a clock that went back never shows it wrongly or hides it.
 */
std::optional<fs::path> DamageNoticeDue(const fs::path& root);
/** Adds every kept copy to notice-seen.txt: the player has seen the notice. */
std::expected<void, std::string> DismissDamageNotice(const fs::path& root);

}  // namespace eatlead::launcher
