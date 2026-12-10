// eatlead launcher - install / verify worker
//
// Copy mode writes each file as <name>.partial, hashes it on the way, and renames it once the
// whole file is written. Finished files are appended to a journal, so a cancelled or crashed copy
// resumes where it stopped. The entry executable is copied last and the marker written after it:
// a folder only counts as installed once the marker exists.

#include "install_job.h"

#include "safe_path.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <format>
#include <set>
#include <unordered_map>
#include <unordered_set>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace eatlead::launcher {

namespace {

constexpr size_t kChunkSize = 4u << 20;
constexpr std::chrono::seconds kJournalSyncInterval{2};
constexpr std::string_view kJournalHeader = "eatlead-install 1";

struct Journal {
  std::string manifest_id;
  std::string source_stamp;
  std::unordered_set<std::string> done;        ///< Lowercase paths copied and matching.
  std::unordered_set<std::string> mismatched;  ///< Lowercase paths copied but not matching.
  bool valid = false;
};

Journal ReadJournal(const fs::path& target) {
  Journal journal;
  auto text = ReadTextFile(target / kJournalName);
  if (!text) return journal;
  std::string_view rest = *text;
  bool first = true;
  while (!rest.empty()) {
    const size_t newline = rest.find('\n');
    if (newline == std::string_view::npos) break;  // A torn last line is ignored.
    std::string_view line = rest.substr(0, newline);
    rest.remove_prefix(newline + 1);
    if (first) {
      // eatlead-install 1 <manifest id> <source stamp>
      if (!line.starts_with(kJournalHeader)) return journal;
      line.remove_prefix(kJournalHeader.size());
      if (line.starts_with(' ')) line.remove_prefix(1);
      const size_t space = line.find(' ');
      journal.manifest_id = std::string(line.substr(0, space));
      journal.source_stamp =
          space == std::string_view::npos ? std::string() : std::string(line.substr(space + 1));
      journal.valid = true;
      first = false;
      continue;
    }
    if (line.size() < 3 || line[1] != ' ') continue;
    const std::string path = ToLowerAscii(line.substr(2));
    if (line[0] == 'D') {
      journal.done.insert(path);
      journal.mismatched.erase(path);
    } else if (line[0] == 'M') {
      journal.mismatched.insert(path);
      journal.done.erase(path);
    }
  }
  return journal;
}

/** The file's place under target, or nothing for a path that would leave it. */
std::optional<fs::path> TargetPath(const fs::path& target, std::string_view relative) {
  return ContainedPath(target, relative);
}

fs::path NearestExisting(fs::path path) {
  std::error_code ec;
  while (!path.empty() && !fs::exists(path, ec) && path != path.parent_path()) path = path.parent_path();
  return path;
}

}  // namespace

PartialInstall FindPartialInstall(const fs::path& target) {
  PartialInstall partial;
  const Journal journal = ReadJournal(target);
  if (!journal.valid) return partial;
  partial.present = true;
  partial.manifest_id = journal.manifest_id;
  partial.source_stamp = journal.source_stamp;
  partial.files_done = journal.done.size();
  return partial;
}

bool HasInstallMarker(const fs::path& target, std::string* manifest_id) {
  auto text = ReadTextFile(target / kMarkerName, 1 << 16);
  if (!text) return false;
  std::string_view rest = *text;
  while (!rest.empty()) {
    const size_t newline = rest.find('\n');
    std::string_view line = rest.substr(0, newline);
    rest.remove_prefix(newline == std::string_view::npos ? rest.size() : newline + 1);
    if (line.starts_with("manifest ")) {
      if (manifest_id) *manifest_id = std::string(line.substr(9));
      return true;
    }
  }
  return false;
}

std::optional<uint64_t> FreeSpace(const InstallPlan& plan, const fs::path& at) {
  const fs::path existing = NearestExisting(at);
  if (plan.free_space) return plan.free_space(existing);
  std::error_code ec;
  const fs::space_info space = fs::space(existing, ec);
  if (ec) return std::nullopt;
  return space.available;
}

uint64_t BytesStillNeeded(const InstallPlan& plan) {
  if (plan.mode != InstallMode::kCopy) return 0;
  uint64_t needed = 0;
  uint64_t largest = 0;
  std::error_code ec;
  for (const SourceFile& file : plan.source->Files()) {
    if (plan.manifest->IsSkipped(file.path) || !plan.manifest->Find(file.path)) continue;
    const auto target = TargetPath(plan.target, file.path);
    if (!target) continue;
    largest = std::max(largest, file.size);
    const uint64_t existing = fs::file_size(*target, ec);
    if (ec || existing != file.size) needed += file.size;
  }
  return needed + largest;
}

uint64_t DeletePartialInstall(const fs::path& target, const DiscManifest& manifest) {
  std::error_code ec;
  std::set<fs::path> folders;
  const fs::path root = target.lexically_normal();
  uint64_t left = 0;
  // Whatever is still there after a remove: a file another program holds, or something else
  // standing where a game file would be (fs::remove never deletes a folder that isn't empty). A
  // file that can't even be looked at (a folder without permission) counts as there: only "no such
  // file" means gone, so not knowing never reads as success.
  const auto remove = [&](const fs::path& path) {
    fs::remove(path, ec);
    const fs::file_status status = fs::symlink_status(path, ec);
    if (ec ? ec != std::errc::no_such_file_or_directory : fs::exists(status)) ++left;
  };
  for (const ManifestFile& file : manifest.Files()) {
    const auto path = TargetPath(target, file.path);
    if (!path) continue;
    remove(*path);
    fs::path partial = *path;
    partial += kPartialSuffix;
    remove(partial);
    for (fs::path dir = path->parent_path(); dir != root && dir.native().size() > root.native().size();
         dir = dir.parent_path()) {
      folders.insert(dir);
    }
  }
  // The journal and marker go last, and only once every file is gone: they are what makes the
  // folder recognisably ours, so a retry (or a later uninstall) can still delete the leftovers.
  if (left == 0) {
    remove(target / kJournalName);
    remove(target / kMarkerName);
  }
  // Deepest folders first; fs::remove only removes empty ones.
  for (auto it = folders.rbegin(); it != folders.rend(); ++it) fs::remove(*it, ec);
  return left;
}

std::string FlushInstalledFiles(const fs::path& target, const DiscManifest& manifest) {
#ifndef _WIN32
  // A file's fsync doesn't make its name durable: each folder that holds one is synced as well.
  std::set<fs::path> folders;
#endif
  for (const ManifestFile& file : manifest.Files()) {
    if (manifest.IsSkipped(file.path)) continue;
    const auto path = TargetPath(target, file.path);
    if (!path) return std::format("{} has an unusable name", file.path);
#ifdef _WIN32
    const HANDLE handle = CreateFileW(path->c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    const bool ok = handle != INVALID_HANDLE_VALUE && FlushFileBuffers(handle);
    if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
#else
    const int fd = ::open(path->c_str(), O_RDONLY);
    const bool ok = fd >= 0 && ::fsync(fd) == 0;
    if (fd >= 0) ::close(fd);
#endif
    if (!ok) return std::format("{} couldn't be saved to the disk", file.path);
#ifndef _WIN32
    folders.insert(path->parent_path());
#endif
  }
#ifndef _WIN32
  for (const fs::path& folder : folders) {
    const int fd = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY);
    // Some file systems can't sync a folder (EINVAL): their names are as safe as they get.
    const bool ok = fd >= 0 && (::fsync(fd) == 0 || errno == EINVAL);
    if (fd >= 0) ::close(fd);
    if (!ok) return std::format("the folder {} couldn't be saved to the disk", PathToUtf8(folder));
  }
#endif
  return {};
}

void DeleteResumeState(const fs::path& target, const DiscManifest& manifest) {
  std::error_code ec;
  for (const ManifestFile& file : manifest.Files()) {
    if (const auto path = TargetPath(target, file.path)) {
      fs::path partial = *path;
      partial += kPartialSuffix;
      fs::remove(partial, ec);
    }
  }
  fs::remove(target / kJournalName, ec);
}

// InstallJob ----------------------------------------------------------------------------------------

InstallJob::InstallJob(InstallPlan plan) : plan_(std::move(plan)) {}

InstallJob::~InstallJob() {
  Cancel();
  if (thread_.joinable()) thread_.join();
}

void InstallJob::Start() {
  if (state_ != JobState::kIdle) return;
  state_ = JobState::kRunning;
  thread_ = std::thread([this] { Run(); });
}

void InstallJob::Cancel() { cancel_ = true; }

bool InstallJob::Finished() const {
  const JobState state = state_.load();
  return state == JobState::kDone || state == JobState::kCancelled || state == JobState::kFailed;
}

std::string InstallJob::CurrentFile() const {
  std::lock_guard lock(mutex_);
  return current_;
}

InstallReport InstallJob::Report() const {
  std::lock_guard lock(mutex_);
  InstallReport report = report_;
  report.state = state_.load();
  return report;
}

void InstallJob::Fail(std::string error) {
  {
    std::lock_guard lock(mutex_);
    report_.error = std::move(error);
  }
  state_ = JobState::kFailed;
}

void InstallJob::AcceptProblems() {
  if (thread_.joinable()) thread_.join();
  if (state_ != JobState::kNeedsDecision) return;
  if (Finalize(true)) state_ = JobState::kDone;
}

bool InstallJob::CopyOrVerify(const SourceFile& file, const ManifestFile* expected, bool* matched) {
  const bool copy = plan_.mode == InstallMode::kCopy;
  fs::path final_path;
  if (copy) {
    const auto contained = TargetPath(plan_.target, file.path);
    if (!contained) {
      Fail(std::format("A file in your game copy has an unusable name ({}). Make a new copy of the disc.",
                       file.path));
      return false;
    }
    final_path = *contained;
  }
  fs::path partial_path = final_path;
  partial_path += kPartialSuffix;
  FileWriter writer;
  std::error_code ec;
  if (copy) {
    fs::create_directories(final_path.parent_path(), ec);
    if (auto created = writer.Create(partial_path); !created) {
      Fail(created.error());
      return false;
    }
  }
  Xxh3Hasher hasher;
  for (uint64_t pos = 0; pos < file.size;) {
    if (cancel_) {
      writer.Close();
      if (copy) fs::remove(partial_path, ec);
      return false;
    }
    const size_t chunk = static_cast<size_t>(std::min<uint64_t>(kChunkSize, file.size - pos));
    if (!plan_.source->Read(file, pos, buffer_.data(), chunk)) {
      writer.Close();
      if (copy) fs::remove(partial_path, ec);
      Fail(plan_.source->IsImage()
               ? std::string("Part of your game file couldn't be read. If it's on a USB drive, check "
                             "it's still connected. Otherwise the file may be damaged: copy it "
                             "again from where you made it.")
               : std::string("Some game files couldn't be read. Check the folder is still there, "
                             "then press Try again."));
      return false;
    }
    hasher.Update(buffer_.data(), chunk);
    if (copy && !writer.Write(buffer_.data(), chunk)) {
      const std::string why = LastErrorText();
      writer.Close();
      fs::remove(partial_path, ec);
      const auto free = FreeSpace(plan_, plan_.target);
      if (free && *free < (64u << 20)) {
        Fail("The drive ran out of free space. Free up some space (or choose another place to "
             "install), then press Try again. What's already copied is kept.");
      } else {
        Fail(std::format("The game files couldn't be saved to {} ({}). Check that the drive is "
                         "connected, then press Try again.",
                         PathToUtf8(plan_.target), why));
      }
      return false;
    }
    pos += chunk;
    bytes_done_ += chunk;
  }
  if (copy) {
    if (!writer.Close()) {
      fs::remove(partial_path, ec);
      Fail(std::format("Couldn't write '{}': {}", PathToUtf8(final_path), LastErrorText()));
      return false;
    }
    fs::rename(partial_path, final_path, ec);
    if (ec) {
      fs::remove(partial_path, ec);
      Fail(std::format("Couldn't finish '{}': {}", PathToUtf8(final_path), ec.message()));
      return false;
    }
  }
  *matched = expected && expected->size == file.size && expected->Accepts(hasher.Final());
  return true;
}

void InstallJob::Run() {
  buffer_.resize(kChunkSize);
  const DiscManifest& manifest = *plan_.manifest;
  const bool copy = plan_.mode == InstallMode::kCopy;
  std::error_code ec;

  // The work list in read order, with the entry executable last. Only files the manifest knows
  // are installed: anything else in a disc image is untrusted and not part of the game.
  std::vector<const SourceFile*> work;
  std::unordered_set<std::string> present;
  for (const SourceFile& file : plan_.source->Files()) {
    if (manifest.IsSkipped(file.path)) continue;
    if (!manifest.Find(file.path)) {
      std::lock_guard lock(mutex_);
      ++report_.extra_files;
      continue;
    }
    present.insert(ToLowerAscii(file.path));
    work.push_back(&file);
  }
  std::ranges::stable_partition(work, [&](const SourceFile* file) {
    return !EqualsNoCase(file->path, manifest.Entry());
  });
  {
    std::lock_guard lock(mutex_);
    for (const ManifestFile& file : manifest.Files()) {
      if (!present.contains(ToLowerAscii(file.path))) report_.missing.push_back(file.path);
    }
  }
  uint64_t total = 0;
  for (const SourceFile* file : work) total += file->size;
  bytes_total_ = total;
  files_total_ = work.size();

  // Resume from the journal when it belongs to this manifest and source.
  Journal journal;
  FileWriter journal_writer;
  if (copy) {
    // Space first: a refused copy must leave an existing install as it was.
    const uint64_t needed = BytesStillNeeded(plan_);
    if (const auto free = FreeSpace(plan_, plan_.target); free && *free < needed + plan_.headroom) {
      Fail(std::format("There isn't enough free space. The game needs {:.1f} GB more and the drive has "
                       "{:.1f} GB free. Free up some space, or choose another place to install.",
                       (needed + plan_.headroom) / 1e9, *free / 1e9));
      return;
    }
    fs::create_directories(plan_.target, ec);
    if (ec) {
      Fail(std::format("Couldn't create '{}': {}", PathToUtf8(plan_.target), ec.message()));
      return;
    }
    fs::remove(plan_.target / kMarkerName, ec);  // Not installed while a copy is in progress.
    journal = ReadJournal(plan_.target);
    const bool resume = journal.valid && journal.manifest_id == manifest.Id() &&
                        journal.source_stamp == plan_.source_stamp;
    if (!resume) {
      journal = {};
      if (auto created = journal_writer.Create(plan_.target / kJournalName); !created) {
        Fail(created.error());
        return;
      }
      const std::string header =
          std::format("{} {} {}\n", kJournalHeader, manifest.Id(), plan_.source_stamp);
      journal_writer.Write(header.data(), header.size());
      journal_writer.Sync();
    } else {
      {
        std::lock_guard lock(mutex_);
        report_.resumed = true;
      }
      if (auto opened = journal_writer.OpenAppend(plan_.target / kJournalName); !opened) {
        Fail(opened.error());
        return;
      }
    }
  }

  auto last_sync = std::chrono::steady_clock::now();
  uint64_t bytes_since_sync = 0;
  for (const SourceFile* file : work) {
    if (cancel_) break;
    {
      std::lock_guard lock(mutex_);
      current_ = file->path;
    }
    const ManifestFile* expected = manifest.Find(file->path);
    const std::string key = ToLowerAscii(file->path);
    if (copy && journal.done.contains(key)) {
      const auto target = TargetPath(plan_.target, file->path);
      const uint64_t size = target ? fs::file_size(*target, ec) : 0;
      if (target && !ec && size == file->size) {
        bytes_done_ += file->size;
        ++files_done_;
        continue;
      }
    }
    bool matched = false;
    if (!CopyOrVerify(*file, expected, &matched)) {
      if (cancel_ && state_ == JobState::kRunning) break;
      return;  // Failed; the journal keeps what's done.
    }
    if (!matched) {
      if (EqualsNoCase(file->path, manifest.Entry())) {
        Fail(std::format("{} changed while installing. Check the disc image or folder.",
                         file->path));
        return;
      }
      std::lock_guard lock(mutex_);
      report_.mismatched.push_back(file->path);
    }
    if (copy) {
      const std::string line = std::format("{} {}\n", matched ? 'D' : 'M', file->path);
      journal_writer.Write(line.data(), line.size());
      // Persist often enough that a crash loses little: every couple of seconds or 256 MB. Not
      // by file count: the ~9,000 small sound files made that a disk flush every few dozen
      // milliseconds, which a hard disk feels. A line lost in a crash only means that file is
      // copied again on resume.
      bytes_since_sync += file->size;
      const auto now = std::chrono::steady_clock::now();
      if (now - last_sync >= kJournalSyncInterval || bytes_since_sync >= (256u << 20)) {
        journal_writer.Sync();
        last_sync = now;
        bytes_since_sync = 0;
      }
    }
    ++files_done_;
    if (plan_.after_file) plan_.after_file();
  }
  journal_writer.Sync();
  journal_writer.Close();
  if (cancel_) {
    state_ = JobState::kCancelled;
    return;
  }
  {
    std::lock_guard lock(mutex_);
    report_.files = files_done_;
    report_.bytes = bytes_done_;
    if (!report_.mismatched.empty() || !report_.missing.empty()) {
      state_ = JobState::kNeedsDecision;
      return;
    }
  }
  if (Finalize(false)) state_ = JobState::kDone;
}

bool InstallJob::Finalize(bool override_accepted) {
  {
    std::lock_guard lock(mutex_);
    report_.override_accepted = override_accepted;
  }
  if (plan_.mode != InstallMode::kCopy) return true;
  std::error_code ec;
  const std::string marker = std::format(
      "manifest {}\nfiles {}\nbytes {}\noverride {}\n", plan_.manifest->Id(), files_done_.load(),
      bytes_done_.load(), override_accepted ? 1 : 0);
  if (auto written = WriteFileAtomic(plan_.target / kMarkerName, marker); !written) {
    Fail(written.error());
    return false;
  }
  fs::remove(plan_.target / kJournalName, ec);
  return true;
}

}  // namespace eatlead::launcher
