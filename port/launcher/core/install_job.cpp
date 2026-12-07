// eatlead launcher - install / verify worker
//
// Copy mode writes each file as <name>.partial, hashes it on the way, and renames it once the
// whole file is written. Finished files are appended to a journal, so a cancelled or crashed copy
// resumes where it stopped. The entry executable is copied last and the marker written after it:
// a folder only counts as installed once the marker exists.

#include "install_job.h"

#include <algorithm>
#include <format>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace eatlead::launcher {

namespace {

constexpr size_t kChunkSize = 4u << 20;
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

fs::path TargetPath(const fs::path& target, std::string_view relative) {
  return target / PathFromUtf8(relative);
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

uint64_t BytesStillNeeded(const InstallPlan& plan) {
  Journal journal;
  if (plan.mode == InstallMode::kCopy) {
    journal = ReadJournal(plan.target);
    if (journal.manifest_id != plan.manifest->Id() || journal.source_stamp != plan.source_stamp) {
      journal = {};
    }
  }
  uint64_t needed = 0;
  for (const SourceFile& file : plan.source->Files()) {
    if (plan.manifest->IsSkipped(file.path)) continue;
    if (journal.done.contains(ToLowerAscii(file.path))) continue;
    needed += file.size;
  }
  return needed;
}

void DeletePartialInstall(const fs::path& target, const DiscManifest& manifest) {
  std::error_code ec;
  std::set<fs::path> folders;
  const auto remove_file = [&](std::string_view relative) {
    const fs::path path = TargetPath(target, relative);
    fs::remove(path, ec);
    fs::path partial = path;
    partial += kPartialSuffix;
    fs::remove(partial, ec);
    for (fs::path dir = path.parent_path(); dir != target && dir.has_relative_path() &&
                                            dir.native().size() > target.native().size();
         dir = dir.parent_path()) {
      folders.insert(dir);
    }
  };
  for (const ManifestFile& file : manifest.Files()) remove_file(file.path);
  // Files the journal recorded that the manifest doesn't know (extras from another dump).
  if (auto text = ReadTextFile(target / kJournalName)) {
    std::string_view rest = *text;
    while (!rest.empty()) {
      const size_t newline = rest.find('\n');
      std::string_view line = rest.substr(0, newline);
      rest.remove_prefix(newline == std::string_view::npos ? rest.size() : newline + 1);
      if (line.size() > 2 && (line[0] == 'D' || line[0] == 'M') && line[1] == ' ') {
        const std::string_view relative = line.substr(2);
        if (relative.find("..") == std::string_view::npos) remove_file(relative);
      }
    }
  }
  fs::remove(target / kJournalName, ec);
  fs::remove(target / kMarkerName, ec);
  // Deepest folders first; fs::remove only removes empty ones.
  for (auto it = folders.rbegin(); it != folders.rend(); ++it) fs::remove(*it, ec);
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
  const fs::path final_path = copy ? TargetPath(plan_.target, file.path) : fs::path();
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
      const fs::space_info space = fs::space(plan_.target, ec);
      if (!ec && space.available < (64u << 20)) {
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

  // The work list in read order, with the entry executable last.
  std::vector<const SourceFile*> work;
  std::unordered_set<std::string> present;
  for (const SourceFile& file : plan_.source->Files()) {
    if (manifest.IsSkipped(file.path)) continue;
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
      report_.resumed = true;
      if (auto opened = journal_writer.OpenAppend(plan_.target / kJournalName); !opened) {
        Fail(opened.error());
        return;
      }
    }
    // Disk space for what's left.
    uint64_t needed = 0;
    for (const SourceFile* file : work) {
      if (!journal.done.contains(ToLowerAscii(file->path))) needed += file->size;
    }
    const fs::space_info space = fs::space(plan_.target, ec);
    if (!ec && space.available < needed + kSpaceHeadroom) {
      Fail(std::format("There isn't enough free space. The game needs {:.1f} GB and the drive has "
                       "{:.1f} GB free. Free up some space, or choose another place to install.",
                       (needed + kSpaceHeadroom) / 1e9, space.available / 1e9));
      return;
    }
  }

  uint32_t since_sync = 0;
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
      const uint64_t size = fs::file_size(TargetPath(plan_.target, file->path), ec);
      if (!ec && size == file->size) {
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
    if (!expected) {
      std::lock_guard lock(mutex_);
      ++report_.extra_files;
      matched = true;  // Nothing to compare against.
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
      // Persist often enough that a crash loses little: every 50 files or 256 MB.
      bytes_since_sync += file->size;
      if (++since_sync >= 50 || bytes_since_sync >= (256u << 20)) {
        journal_writer.Sync();
        since_sync = 0;
        bytes_since_sync = 0;
      }
    }
    ++files_done_;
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
