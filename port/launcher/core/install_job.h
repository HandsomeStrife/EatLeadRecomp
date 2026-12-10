// eatlead launcher - the install / verify worker: copy, hash, resume, cancel

#pragma once

#include <atomic>
#include <functional>
#include <optional>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "disc_manifest.h"
#include "game_source.h"

namespace eatlead::launcher {

inline constexpr std::string_view kJournalName = ".eatlead-install.log";
inline constexpr std::string_view kMarkerName = ".eatlead-installed";
inline constexpr std::string_view kPartialSuffix = ".partial";
/** Free space kept on top of the game files, for the shader cache and saves. */
inline constexpr uint64_t kSpaceHeadroom = 1ull << 30;

enum class InstallMode {
  kCopy,    ///< Copy into the target folder, hashing on the way.
  kVerify,  ///< Hash the source where it is (a folder used in place, or the ISO itself).
};

enum class JobState { kIdle, kRunning, kNeedsDecision, kDone, kCancelled, kFailed };

struct InstallPlan {
  GameSource* source = nullptr;
  const DiscManifest* manifest = nullptr;
  fs::path target;           ///< Copy mode only.
  InstallMode mode = InstallMode::kCopy;
  std::string source_stamp;  ///< Identifies the source for resume.
  uint64_t headroom = kSpaceHeadroom;  ///< Free space kept on top of what the copy needs.
  /** Free bytes at a path; empty uses std::filesystem::space. Tests inject a small disk. */
  std::function<std::optional<uint64_t>(const fs::path&)> free_space;
  /** Called on the worker after each file is finished. Tests use it to cancel at a known point. */
  std::function<void()> after_file;
};

/** Free bytes at a path (or its nearest existing parent), through plan.free_space when set. */
std::optional<uint64_t> FreeSpace(const InstallPlan& plan, const fs::path& at);

struct InstallReport {
  JobState state = JobState::kIdle;
  std::string error;
  std::vector<std::string> mismatched;  ///< Hash or size differs from every known dump.
  std::vector<std::string> missing;     ///< In the manifest, not in the source.
  uint64_t extra_files = 0;             ///< In the source, not in the manifest (never copied).
  uint64_t files = 0;
  uint64_t bytes = 0;
  bool resumed = false;
  bool override_accepted = false;
};

/** What a previous, unfinished copy left in a folder. */
struct PartialInstall {
  bool present = false;
  std::string manifest_id;
  std::string source_stamp;
  uint64_t files_done = 0;
};

PartialInstall FindPartialInstall(const fs::path& target);
bool HasInstallMarker(const fs::path& target, std::string* manifest_id = nullptr);

/**
 * Disk space a copy into plan.target still needs: the size of every manifest file whose target is
 * missing or has the wrong size, plus the largest file (it is written as .partial next to the old
 * one before replacing it). A repair over an existing install needs little more than that one
 * file. Excludes plan.headroom.
 */
uint64_t BytesStillNeeded(const InstallPlan& plan);

/**
 * Deletes what a copy wrote into target: the manifest's files and their .partial files (only
 * paths that stay inside target), the journal and the marker, then folders left empty. Never
 * anything else, so a folder the player chose keeps their files.
 * Returns how many of those files are still there afterwards (in use, unreadable, or not ours to
 * delete). While any are, the journal and marker stay, so the folder still reads as ours.
 */
uint64_t DeletePartialInstall(const fs::path& target, const DiscManifest& manifest);

/**
 * Asks the OS to put every installed game file in target on the disk itself (a copy is closed
 * and renamed but not flushed, for speed). Returns an error naming the first file that couldn't
 * be, or empty. Run before the source is deleted, so a power cut can't lose both.
 */
std::string FlushInstalledFiles(const fs::path& target, const DiscManifest& manifest);

/** Deletes only the resume journal and any .partial files: the installed files stay. */
void DeleteResumeState(const fs::path& target, const DiscManifest& manifest);

class InstallJob {
 public:
  explicit InstallJob(InstallPlan plan);
  ~InstallJob();
  InstallJob(const InstallJob&) = delete;
  InstallJob& operator=(const InstallJob&) = delete;

  void Start();
  /** Asks the worker to stop after the current chunk. Finished files are kept for a resume. */
  void Cancel();
  /** After kNeedsDecision: accept the listed problems and finish the install. */
  void AcceptProblems();

  JobState State() const { return state_.load(); }
  bool Finished() const;
  uint64_t BytesDone() const { return bytes_done_.load(); }
  uint64_t BytesTotal() const { return bytes_total_.load(); }
  uint64_t FilesDone() const { return files_done_.load(); }
  uint64_t FilesTotal() const { return files_total_.load(); }
  std::string CurrentFile() const;
  /** Valid once Finished() or kNeedsDecision. */
  InstallReport Report() const;

 private:
  void Run();
  bool CopyOrVerify(const SourceFile& file, const ManifestFile* expected, bool* matched);
  bool Finalize(bool override_accepted);
  void Fail(std::string error);

  InstallPlan plan_;
  std::thread thread_;
  std::atomic<JobState> state_{JobState::kIdle};
  std::atomic<bool> cancel_{false};
  std::atomic<uint64_t> bytes_done_{0}, bytes_total_{0}, files_done_{0}, files_total_{0};
  mutable std::mutex mutex_;
  std::string current_;
  InstallReport report_;
  std::vector<uint8_t> buffer_;
};

}  // namespace eatlead::launcher
