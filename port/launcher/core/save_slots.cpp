// eatlead launcher - save slots

#include "save_slots.h"

#include <algorithm>
#include <iterator>
#include <cerrno>
#include <array>
#include <cstdlib>
#include <format>
#include <sstream>
#include <thread>

#include "eatlead_toml.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace eatlead::launcher {

namespace {

constexpr std::string_view kTitleFolder = "445007EB";

/** The level map ids in the order of the game's own map table (Games\...gam, offset 0xD50). */
constexpr std::array<uint64_t, kChapterCount> kChapterMaps = {
    0x342BE9DB1B25FC10ull,  // 1 (the intro map 3E7ADF58B645E78E plays first, then this)
    0x0DF708E29F347245ull, 0x72D4559F7072D4DCull, 0xAB3C8AD81F82DF5Bull, 0x22C8E206AC1BEDA3ull,
    0x92D9B0CFF2E94C1Cull, 0xB52335D45509C50Eull, 0x855873637D516443ull,
};
constexpr uint64_t kIntroMap = 0x3E7ADF58B645E78Eull;
/** Every save the game wrote starts with these bytes (seen in every one, new game or level). */
constexpr uint8_t kSaveHeader[] = {0x00, 0x01, 0xBD, 0x17};

/** A real folder: not a file, a symbolic link or a junction pointing somewhere else. */
bool IsPlainFolder(const fs::path& path) {
  std::error_code ec;
  return fs::symlink_status(path, ec).type() == fs::file_type::directory;
}

bool Exists(const fs::path& path) {
  std::error_code ec;
  return fs::symlink_status(path, ec).type() != fs::file_type::not_found && !ec;
}

std::optional<std::chrono::system_clock::time_point> ModifiedTime(const fs::path& file) {
  std::error_code ec;
  const fs::file_time_type time = fs::last_write_time(file, ec);
  if (ec) return std::nullopt;
  return std::chrono::time_point_cast<std::chrono::system_clock::duration>(std::chrono::clock_cast<std::chrono::system_clock>(time));
}

bool IsSaveFile(const std::string& name) { return name.starts_with("Save") && name.ends_with(".sav"); }

/** Every file under the folders, keyed by its path relative to base ('/' separated). */
std::expected<std::map<std::string, std::vector<uint8_t>>, std::string> ReadTree(const std::vector<fs::path>& folders,
                                                                                 const fs::path& base) {
  std::map<std::string, std::vector<uint8_t>> files;
  for (const fs::path& folder : folders) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(folder, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      auto bytes = ReadWholeFile(it->path(), 16ull << 20);
      if (!bytes) return std::unexpected(bytes.error());
      files[fs::relative(it->path(), base, ec).generic_string()] = std::move(*bytes);
    }
    if (ec) return std::unexpected(std::format("can't read {}: {}", PathToUtf8(folder), ec.message()));
  }
  return files;
}

/** What a tree of save files holds: whether there's a save, and why it looks damaged, if it does. */
struct TreeCheck {
  bool has_save = false;
  std::string damage;
};

TreeCheck CheckTree(const std::map<std::string, std::vector<uint8_t>>& files) {
  TreeCheck check;
  for (const auto& [name, bytes] : files) {
    const std::string file = fs::path(name).filename().string();
    if (file.starts_with("Profile") && bytes.size() != kProfileFileSize) {
      return {false, std::format("{} is {} bytes, not {}", name, bytes.size(), kProfileFileSize)};
    }
    if (!IsSaveFile(file)) continue;
    if (bytes.size() != kSaveFileSize) {
      return {false, std::format("{} is {} bytes, not {}", name, bytes.size(), kSaveFileSize)};
    }
    if (!LooksLikeGameSave(bytes)) {
      return {false, std::format("{} isn't a save the game wrote (no header, or no level it has)", name)};
    }
    check.has_save = true;
  }
  return check;
}

/** Writes the files under folder, replacing anything there. On a failure, nothing is left. */
std::expected<void, std::string> WriteTree(const std::map<std::string, std::vector<uint8_t>>& files,
                                           const fs::path& folder) {
  std::error_code ec;
  fs::remove_all(folder, ec);
  for (const auto& [name, bytes] : files) {
    const fs::path file = folder / PathFromUtf8(name);
    fs::create_directories(file.parent_path(), ec);
    FileWriter writer;
    if (!writer.Create(file) || !writer.Write(bytes.data(), bytes.size()) || !writer.Sync() || !writer.Close()) {
      fs::remove_all(folder, ec);
      return std::unexpected(std::format("can't write {}", PathToUtf8(file)));
    }
  }
  return {};
}

std::string Stamp() {
  const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
  return std::format("{:%Y%m%d-%H%M%S}", now);
}

enum class LockResult { kTaken, kInUse, kUnavailable };

/** One try at the lock file. kUnavailable: it couldn't even be opened (a read-only folder). */
LockResult TryLockFile(const fs::path& file, intptr_t* handle_out) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
#ifdef _WIN32
  HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return LockResult::kUnavailable;
  OVERLAPPED at{};
  if (!LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &at)) {
    const DWORD error = GetLastError();
    CloseHandle(handle);
    return error == ERROR_LOCK_VIOLATION || error == ERROR_IO_PENDING ? LockResult::kInUse : LockResult::kUnavailable;
  }
  *handle_out = reinterpret_cast<intptr_t>(handle);
#else
  const int fd = open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  if (fd < 0) return LockResult::kUnavailable;
  if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
    const int error = errno;
    close(fd);
    return error == EWOULDBLOCK ? LockResult::kInUse : LockResult::kUnavailable;
  }
  *handle_out = fd;
#endif
  return LockResult::kTaken;
}

void UnlockFile(intptr_t handle) {
#ifdef _WIN32
  CloseHandle(reinterpret_cast<HANDLE>(handle));
#else
  close(static_cast<int>(handle));
#endif
}

#ifdef _WIN32
std::wstring Widen(std::string_view text) {
  if (text.empty()) return {};
  const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
  return out;
}

/** The Recycle Bin, on a thread of its own with COM started (the shell may show a warning). */
std::expected<void, std::string> RecycleWindows(const std::vector<fs::path>& paths) {
  std::expected<void, std::string> result;
  std::thread([&] {
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    std::wstring from;
    for (const fs::path& path : paths) {
      from += fs::absolute(path).make_preferred().wstring();
      from.push_back(L'\0');
    }
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    // FOF_ALLOWUNDO is the Recycle Bin. Where Windows can't recycle (a drive without one, a folder
    // too big), FOF_WANTNUKEWARNING asks the player before anything is deleted for good.
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_WANTNUKEWARNING;
    const int code = SHFileOperationW(&op);
    result = ShellDeleteResult(code, op.fAnyOperationsAborted);
    if (com) CoUninitialize();
  }).join();
  return result;
}
#endif

}  // namespace

std::expected<void, std::string> ShellDeleteResult(int code, bool aborted) {
  constexpr int kErrorCancelled = 0x4C7;  // ERROR_CANCELLED
  constexpr int kOpCancelled = 0x75;      // DE_OPCANCELLED
  if (code == kErrorCancelled || code == kOpCancelled || (code == 0 && aborted)) {
    return std::unexpected(std::string(kTrashCancelled));
  }
  if (code != 0) return std::unexpected(std::format("Windows couldn't move it to the Recycle Bin (error {:#x})", code));
  return {};
}

fs::path SlotLayout::Root(int slot) const {
  if (slot <= 1) return config_root / "user";
  return SlotsFolder() / std::to_string(slot);
}

fs::path SlotLayout::LockFile(int slot) const {
  return config_root / "slot-locks" / std::format("{}.lock", slot);
}

std::optional<int> ParseSlotNumber(std::string_view text) {
  if (text.empty() || text.size() > 2 || text[0] == '0') return std::nullopt;
  int value = 0;
  for (char c : text) {
    if (c < '0' || c > '9') return std::nullopt;
    value = value * 10 + (c - '0');
  }
  if (value < 1 || value > kMaxSlots) return std::nullopt;
  return value;
}

std::vector<int> ListSlots(const SlotLayout& layout) {
  std::vector<int> slots{1};
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(layout.SlotsFolder(), ec)) {
    const auto number = ParseSlotNumber(PathToUtf8(entry.path().filename()));
    if (number && *number > 1 && IsPlainFolder(entry.path())) slots.push_back(*number);
  }
  std::sort(slots.begin(), slots.end());
  return slots;
}

bool SlotExists(const SlotLayout& layout, int slot) {
  if (slot == 1) return true;
  const std::vector<int> slots = ListSlots(layout);
  return std::find(slots.begin(), slots.end(), slot) != slots.end();
}

std::string CleanSlotName(std::string_view name) {
  std::string out;
  for (size_t i = 0; i < name.size();) {
    const auto byte = static_cast<unsigned char>(name[i]);
    // Whole UTF-8 characters only: a broken one would make slots.toml unreadable.
    const size_t length = byte < 0x80 ? 1 : byte >= 0xC2 && byte <= 0xDF ? 2 : byte >= 0xE0 && byte <= 0xEF ? 3
                          : byte >= 0xF0 && byte <= 0xF4 ? 4 : 0;
    bool whole = length > 0 && i + length <= name.size();
    for (size_t k = 1; whole && k < length; ++k) whole = (static_cast<unsigned char>(name[i + k]) & 0xC0) == 0x80;
    if (whole && length > 2) {
      // No overlong forms, surrogates or values past U+10FFFF: a strict TOML reader refuses them.
      const auto next = static_cast<unsigned char>(name[i + 1]);
      whole = !(byte == 0xE0 && next < 0xA0) && !(byte == 0xED && next > 0x9F) && !(byte == 0xF0 && next < 0x90) &&
              !(byte == 0xF4 && next > 0x8F);
    }
    if (!whole) {
      ++i;
      continue;
    }
    if (length > 1 || (byte >= 0x20 && byte != 0x7F)) out.append(name.substr(i, length));
    i += length;
  }
  const size_t first = out.find_first_not_of(' ');
  if (first == std::string::npos) return {};
  out = out.substr(first, out.find_last_not_of(' ') - first + 1);
  if (out.size() > kMaxSlotNameBytes) {
    size_t cut = kMaxSlotNameBytes;
    while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
    out.resize(cut);
    while (!out.empty() && out.back() == ' ') out.pop_back();
  }
  return out;
}

SlotMetadata SlotMetadata::Load(const fs::path& file, std::string* warning) {
  SlotMetadata metadata;
  if (!Exists(file)) return metadata;
  auto text = ReadTextFile(file, 1 << 20);
  if (!text) {
    if (warning) *warning = text.error();
    return metadata;
  }
  toml::parse_result parsed = toml::parse(*text);
  if (!parsed) {
    if (warning) *warning = std::format("{} is damaged: {}", PathToUtf8(file.filename()), parsed.error().description());
    return metadata;
  }
  const toml::table& root = parsed.table();
  if (auto last = root["last"].value<int64_t>(); last && *last >= 1 && *last <= kMaxSlots) {
    metadata.last = static_cast<int>(*last);
  }
  if (const toml::table* names = root["names"].as_table()) {
    for (const auto& [key, value] : *names) {
      const auto number = ParseSlotNumber(key.str());
      const auto name = value.value<std::string>();
      if (number && name && !CleanSlotName(*name).empty()) metadata.names[*number] = CleanSlotName(*name);
    }
  }
  return metadata;
}

std::expected<void, std::string> SlotMetadata::Save(const fs::path& file) const {
  toml::table names;
  for (const auto& [number, name] : this->names) {
    if (!name.empty()) names.insert(std::to_string(number), name);
  }
  toml::table root{{"last", last}, {"names", names}};
  std::ostringstream out;
  out << "# Save slot names and the slot played last, for the game's save picker. The game itself\n"
         "# never reads this file; the saves are in user\\ (slot 1) and user-slots\\<n>\\.\n"
      << root << "\n";
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  return WriteFileAtomic(file, out.str());
}

std::optional<int> ChapterOfMap(uint64_t map_id) {
  if (map_id == kIntroMap) return 1;
  for (size_t i = 0; i < kChapterMaps.size(); ++i) {
    if (kChapterMaps[i] == map_id) return static_cast<int>(i) + 1;
  }
  return std::nullopt;
}

uint64_t SaveMapId(const uint8_t* id) {
  uint64_t map = 0;
  for (int i = 0; i < 8; ++i) map = (map << 8) | id[i];  // big-endian, as the console wrote it
  return map;
}

bool LooksLikeGameSave(const std::vector<uint8_t>& bytes) {
  if (bytes.size() != kSaveFileSize || !std::equal(std::begin(kSaveHeader), std::end(kSaveHeader), bytes.begin())) {
    return false;
  }
  const uint64_t map = SaveMapId(bytes.data() + 8);
  return map == 0 || ChapterOfMap(map).has_value();
}

std::vector<fs::path> GameSaveFolders(const fs::path& root) {
  std::vector<fs::path> folders;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(root, ec)) {
    const fs::path title = entry.path() / kTitleFolder;
    if (IsPlainFolder(entry.path()) && IsPlainFolder(title)) folders.push_back(title);
  }
  std::sort(folders.begin(), folders.end());
  return folders;
}

SlotProgress ReadProgress(const fs::path& root) {
  SlotProgress progress;
  fs::path save;
  fs::path profile;
  std::optional<std::chrono::system_clock::time_point> save_time;
  for (const fs::path& folder : GameSaveFolders(root)) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(folder, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      const std::string name = PathToUtf8(it->path().filename());
      if (IsSaveFile(name) && it->file_size(ec) > 0) {
        const auto time = ModifiedTime(it->path());
        if (save.empty() || (time && save_time && *time > *save_time)) {
          save = it->path();
          save_time = time;
        }
      } else if (name.starts_with("Profile")) {
        profile = it->path();
      }
    }
  }
  if (!save.empty()) {
    progress.state = SlotState::kSaved;
    progress.last_played = save_time;
    std::error_code ec;
    progress.damaged = fs::file_size(save, ec) != kSaveFileSize;
    FileReader reader;
    uint8_t start[16];
    if (!progress.damaged && reader.Open(save) && reader.ReadAt(0, start, sizeof(start))) {
      const uint64_t map = SaveMapId(start + 8);
      progress.chapter = ChapterOfMap(map);
      // The game's header and no level yet: what the storage check on the main menu writes.
      if (map == 0 && std::equal(std::begin(kSaveHeader), std::end(kSaveHeader), start)) {
        progress.state = SlotState::kStarted;
      }
    }
  } else if (!profile.empty()) {
    progress.state = SlotState::kStarted;
    progress.last_played = ModifiedTime(profile);
  }
  return progress;
}

std::expected<int, std::string> CreateSlot(const SlotLayout& layout) {
  std::error_code ec;
  fs::create_directories(layout.SlotsFolder(), ec);
  if (ec) return std::unexpected(std::format("can't create {}: {}", PathToUtf8(layout.SlotsFolder()), ec.message()));
  for (int slot = 2; slot <= kMaxSlots; ++slot) {
    const fs::path root = layout.Root(slot);
    // Anything already there (a folder, a link, a file) is someone else's: the new slot must start
    // empty, or the game would find a profile and show Continue.
    if (Exists(root)) continue;
    if (fs::create_directory(root, ec)) return slot;
    if (ec) return std::unexpected(std::format("can't create {}: {}", PathToUtf8(root), ec.message()));
  }
  return std::unexpected(std::string("there are already as many save slots as the game allows"));
}

bool SlotLock::TryLock(const SlotLayout& layout, int slot, std::chrono::milliseconds wait) {
  if (Held()) return true;
  const auto until = std::chrono::steady_clock::now() + wait;
  for (;;) {
    intptr_t handle = -1;
    const LockResult result = TryLockFile(layout.LockFile(slot), &handle);
    if (result == LockResult::kTaken) {
      handle_ = handle;
      return true;
    }
    // A lock file that can't be made at all (a read-only folder) mustn't keep the player from
    // their save: only another copy holding it counts.
    if (result == LockResult::kUnavailable) return true;
    if (std::chrono::steady_clock::now() >= until) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

void SlotLock::Unlock() {
  if (!Held()) return;
  UnlockFile(handle_);
  handle_ = kNone;
}

bool SlotInUse(const SlotLayout& layout, int slot) {
  intptr_t handle = -1;
  const LockResult result = TryLockFile(layout.LockFile(slot), &handle);
  if (result == LockResult::kTaken) UnlockFile(handle);
  return result == LockResult::kInUse;
}

std::vector<fs::path> SlotDataToDelete(const SlotLayout& layout, int slot) {
  const fs::path root = layout.Root(slot);
  std::vector<fs::path> paths;
  if (slot > 1) {
    if (IsPlainFolder(root)) paths.push_back(root);
    return paths;
  }
  paths = GameSaveFolders(root);
  for (const char* name : {"achievements", "save-backups"}) {
    if (Exists(root / name)) paths.push_back(root / name);
  }
  return paths;
}

std::expected<void, std::string> MoveToTrash(const std::vector<fs::path>& paths, const fs::path& deleted_folder) {
  if (paths.empty()) return {};
#ifdef _WIN32
  (void)deleted_folder;
  return RecycleWindows(paths);
#else
  std::error_code ec;
  fs::create_directories(deleted_folder, ec);
  if (ec) return std::unexpected(std::format("can't create {}: {}", PathToUtf8(deleted_folder), ec.message()));
  int index = 0;
  for (const fs::path& path : paths) {
    // Numbered, since two profiles' 445007EB folders share a name.
    const fs::path target = deleted_folder / std::format("{}-{}", ++index, PathToUtf8(path.filename()));
    fs::rename(path, target, ec);
    if (ec) return std::unexpected(std::format("can't move {}: {}", PathToUtf8(path), ec.message()));
  }
  return {};
#endif
}

std::expected<void, std::string> DeleteSlot(const SlotLayout& layout, int slot, SlotMetadata& metadata,
                                            const TrashFunction& trash) {
  if (slot > 1 && !SlotExists(layout, slot)) {
    // Also a link or junction in place of the folder: never followed to delete what it points at.
    return std::unexpected(std::format("save slot {} isn't a folder of its own", slot));
  }
  SlotLock lock;
  if (!lock.TryLock(layout, slot)) return std::unexpected(std::string("another copy of the game is using it"));
  const std::vector<fs::path> paths = SlotDataToDelete(layout, slot);
  if (!paths.empty()) {
    auto moved = trash(paths, layout.DeletedFolder() / std::format("{}-slot{}", Stamp(), slot));
    if (!moved) return moved;
  }
  metadata.names.erase(slot);
  if (metadata.last == slot) metadata.last = 1;
  return {};
}

SlotStart ChooseStartSlot(const SlotLayout& layout, const std::optional<std::string>& env_value,
                          const SlotMetadata& metadata) {
  if (env_value) {
    if (const auto slot = ParseSlotNumber(*env_value); slot && SlotExists(layout, *slot)) return {*slot, true};
  }
  if (SlotExists(layout, metadata.last)) return {metadata.last, false};
  return {1, false};
}

bool ShouldShowPicker(size_t slot_count, bool asked, bool from_restart, bool slot_in_use) {
  if (asked || slot_in_use) return true;
  if (from_restart) return false;
  return slot_count > 1;
}

std::optional<std::string> SlotEnvironment() {
#ifdef _WIN32
  wchar_t buffer[16];
  const DWORD size = GetEnvironmentVariableW(L"EATLEAD_SAVE_SLOT", buffer, 16);
  if (size == 0 || size >= 16) return std::nullopt;
  return PathToUtf8(fs::path(std::wstring(buffer, size)));
#else
  const char* value = std::getenv(kSlotEnvVar);
  if (!value) return std::nullopt;
  return std::string(value);
#endif
}

void SetSlotEnvironment(int slot) {
#ifdef _WIN32
  SetEnvironmentVariableW(L"EATLEAD_SAVE_SLOT", Widen(std::to_string(slot)).c_str());
#else
  setenv(kSlotEnvVar, std::to_string(slot).c_str(), 1);
#endif
}

BackupResult RotateSaveBackups(const fs::path& root) {
  const std::vector<fs::path> folders = GameSaveFolders(root);
  if (folders.empty()) return {BackupOutcome::kNoSave, {}};
  auto current = ReadTree(folders, root);
  if (!current) return {BackupOutcome::kFailed, current.error()};
  const TreeCheck check = CheckTree(*current);
  // A save or profile cut short, or the right size but never filled in (a power cut can keep the
  // new size and lose the data): backing it up would push a good backup out.
  if (!check.damage.empty()) return {BackupOutcome::kDamaged, check.damage};
  const bool has_save = check.has_save;
  if (!has_save) return {BackupOutcome::kNoSave, {}};
  const fs::path backups = root / "save-backups";
  const fs::path newest = backups / "1";
  if (IsPlainFolder(newest)) {
    auto previous = ReadTree({newest}, newest);
    // Starting the game again without playing must not rotate the older backups away.
    if (previous && *previous == *current) return {BackupOutcome::kSame, {}};
  }
  std::error_code ec;
  const fs::path staging = backups / "new";
  if (auto written = WriteTree(*current, staging); !written) return {BackupOutcome::kFailed, written.error()};
  // Shift 1 up only as far as the first gap: after a crash between two renames, the next start fills
  // the gap and keeps every older backup. With no gap, the oldest is dropped.
  int gap = 1;
  while (gap <= kSaveBackups && Exists(backups / std::to_string(gap))) ++gap;
  if (gap > kSaveBackups) {
    gap = kSaveBackups;
    fs::remove_all(backups / std::to_string(gap), ec);
    if (ec) return {BackupOutcome::kFailed, std::format("can't drop backup {}: {}", gap, ec.message())};
  }
  for (int i = gap - 1; i >= 1; --i) {
    fs::rename(backups / std::to_string(i), backups / std::to_string(i + 1), ec);
    if (ec) return {BackupOutcome::kFailed, std::format("can't move backup {}: {}", i, ec.message())};
  }
  fs::rename(staging, newest, ec);
  if (ec) return {BackupOutcome::kFailed, std::format("can't keep the new backup: {}", ec.message())};
  return {BackupOutcome::kRotated, {}};
}

namespace {

constexpr std::string_view kStagingSuffix = ".partial";
constexpr std::string_view kNoticeSeenFile = "notice-seen.txt";

/** The kept copies, oldest first (their names are times). Never a copy still being written. */
std::vector<fs::path> KeptCopies(const fs::path& root) {
  std::vector<fs::path> copies;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(BeforeDamageFolder(root), ec)) {
    if (IsPlainFolder(entry.path()) && !PathToUtf8(entry.path().filename()).ends_with(kStagingSuffix)) {
      copies.push_back(entry.path());
    }
  }
  std::sort(copies.begin(), copies.end());
  return copies;
}

}  // namespace

fs::path BeforeDamageFolder(const fs::path& root) { return root / "save-backups" / "before-damage"; }

KeepResult KeepCopyBeforeDamage(const fs::path& root) {
  // The newest backup that is a whole, good save. Backups made before the damage check existed
  // may themselves be damaged.
  const fs::path backups = root / "save-backups";
  std::optional<std::map<std::string, std::vector<uint8_t>>> good;
  for (int i = 1; i <= kSaveBackups && !good; ++i) {
    const fs::path backup = backups / std::to_string(i);
    if (!IsPlainFolder(backup)) continue;
    auto files = ReadTree({backup}, backup);
    if (!files) continue;
    const TreeCheck check = CheckTree(*files);
    if (check.has_save && check.damage.empty()) good = std::move(*files);
  }
  if (!good) return {KeepOutcome::kNoGoodBackup, {}, {}};
  const fs::path kept = BeforeDamageFolder(root);
  for (const fs::path& copy : KeptCopies(root)) {
    // The same save gone bad again (or still bad at the next start): one copy is enough.
    if (auto files = ReadTree({copy}, copy); files && *files == *good) return {KeepOutcome::kAlreadyKept, copy, {}};
  }
  // A new one beside the others, never in place of one: each may be the only copy of a playthrough.
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(kept, ec)) {
    // Left by a crash while a copy was written.
    if (PathToUtf8(entry.path().filename()).ends_with(kStagingSuffix)) fs::remove_all(entry.path(), ec);
  }
  const std::string stamp = Stamp();
  std::string name = stamp;
  for (int n = 2; Exists(kept / name) || Exists(kept / (name + std::string(kStagingSuffix))); ++n) {
    name = std::format("{}-{}", stamp, n);
  }
  const fs::path staging = kept / (name + std::string(kStagingSuffix));
  if (auto written = WriteTree(*good, staging); !written) return {KeepOutcome::kFailed, {}, written.error()};
  fs::rename(staging, kept / name, ec);
  if (ec) {
    fs::remove_all(staging, ec);
    return {KeepOutcome::kFailed, {}, std::format("can't keep the copy: {}", ec.message())};
  }
  return {KeepOutcome::kKept, kept / name, {}};
}

bool IsKeptCopyName(std::string_view name) {
  // yyyymmdd-hhmmss, or with -<n> when that second was taken (Stamp() and KeepCopyBeforeDamage).
  const auto digits = [&](size_t from, size_t count) {
    if (name.size() < from + count) return false;
    for (size_t k = from; k < from + count; ++k) {
      if (name[k] < '0' || name[k] > '9') return false;
    }
    return true;
  };
  if (!digits(0, 8) || name.size() < 15 || name[8] != '-' || !digits(9, 6)) return false;
  if (name.size() == 15) return true;
  return name[15] == '-' && name.size() > 16 && name.size() <= 20 && digits(16, name.size() - 16);
}

std::optional<fs::path> DamageNoticeDue(const fs::path& root) {
  std::vector<std::string> seen;
  if (auto text = ReadTextFile(BeforeDamageFolder(root) / kNoticeSeenFile, 1 << 20)) {
    std::istringstream lines(*text);
    for (std::string line; std::getline(lines, line);) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      if (!line.empty()) seen.push_back(line);
    }
  }
  // Every copy the launcher made that the player hasn't been told about, whatever its name sorts
  // against the others (a clock that went back) and whichever copies they removed since. Folders
  // the player made there themselves are never a reason to say the save is damaged.
  std::optional<fs::path> due;
  for (const fs::path& copy : KeptCopies(root)) {
    const std::string name = PathToUtf8(copy.filename());
    if (IsKeptCopyName(name) && std::find(seen.begin(), seen.end(), name) == seen.end()) due = copy;
  }
  return due;
}

std::expected<void, std::string> DismissDamageNotice(const fs::path& root) {
  // Every kept copy so far: the notice named the newest, in the folder that holds them all.
  std::string text;
  if (auto previous = ReadTextFile(BeforeDamageFolder(root) / kNoticeSeenFile, 1 << 20)) {
    text = *previous;
    if (!text.empty() && text.back() != '\n') text += '\n';
  }
  for (const fs::path& copy : KeptCopies(root)) {
    const std::string name = PathToUtf8(copy.filename());
    if (IsKeptCopyName(name) && text.find(name + "\n") == std::string::npos) text += name + "\n";
  }
  return WriteFileAtomic(BeforeDamageFolder(root) / kNoticeSeenFile, text);
}

}  // namespace eatlead::launcher
