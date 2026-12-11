// eatlead updater - check, download and verify, swap, recover, roll back
//
// Everything lives in <program>/.update/, on the same volume as the program, so every swap is a
// rename. Windows lets a process rename its own running exe and DLLs, so no helper is needed:
//   1. Write journal.toml (state "swapping").
//   2. Per file, write-ahead: record the step in the (synced) journal first, re-check the staged
//      file's SHA-256, then move the current file to .update/backup/ and the staged file in.
//   3. On any failure, or at the next start after a power cut, undo the recorded steps in reverse.
//      Undo works from any half-done state of a step, so the old version always comes back whole.
//   4. State "swapped"; the launcher restarts into the new exe.
//   5. The new exe sees "swapped" and counts boots ("verifying") until the title has run for a
//      while (MarkHealthy, state "done"). Two failed boots in a row offer a rollback.
// Game data, saves, settings and mods are never touched: see IsAllowedUpdatePath.

#pragma once

#include <atomic>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "feed.h"
#include "minisign.h"
#include "semver.h"
#include "update_manifest.h"

namespace eatlead::launcher {

inline constexpr std::string_view kUpdateDirName = ".update";

struct UpdaterContext {
  fs::path program_dir;  ///< Where the exe and DLLs live.
  MinisignPublicKey key;
  Transport* transport = nullptr;
  Version current;
  /**
   * Recomp Launcher updates this copy (RECOMPLAUNCHER=1): nothing is fetched, read from or written
   * to .update, and nothing is offered, swapped or rolled back. See notes/recomp-launcher.md.
   */
  bool managed_elsewhere = false;
  /** Tests only: called after each file move of a swap ("backup", "place", "remove"). */
  std::function<void(std::string_view what, const std::string& path)> after_move;

  fs::path StateDir() const { return program_dir / kUpdateDirName; }
  fs::path JournalPath() const { return StateDir() / "journal.toml"; }
};

/** The release signing key compiled into the exe (release/minisign.pub). */
const MinisignPublicKey& ReleaseKey();

enum class CheckStatus { kUpToDate, kAvailable, kTooOld, kError };

struct CheckResult {
  CheckStatus status = CheckStatus::kError;
  std::optional<UpdateManifest> manifest;
  std::string base_url;  ///< Where update.toml came from, for resolving the package.
  std::string error;
};

/**
 * Fetches update.toml and update.toml.minisig from feed_url (a folder URL ending in '/'), checks the
 * signature, and compares versions. A beta build only follows the beta channel's feed; a stable
 * manifest never offers a prerelease.
 */
CheckResult CheckForUpdate(const UpdaterContext& context, const std::string& feed_url,
                           bool allow_prerelease);

/** Downloads the package, checks its SHA-256, unpacks it and checks every file. */
std::expected<void, std::string> DownloadAndStage(const UpdaterContext& context,
                                                  const CheckResult& check,
                                                  const std::function<bool(uint64_t, uint64_t)>& progress);

/** Swaps the staged files in. On failure everything is put back and the error returned. */
std::expected<void, std::string> ApplyStaged(const UpdaterContext& context,
                                             const UpdateManifest& manifest);

enum class StartupState {
  kNone,           ///< Nothing pending.
  kFinishedSwap,   ///< First start of a new version.
  kVerifying,      ///< A new version that hasn't proved itself yet.
  kSuggestRollback,///< The new version failed to start twice: ask the player.
  kRecovered,      ///< An update was interrupted mid-swap and was undone.
};

struct StartupReport {
  StartupState state = StartupState::kNone;
  std::string from;
  std::string to;
  std::string detail;
};

/** Call early at every start. Completes or undoes an interrupted swap and counts boots. */
StartupReport FinishPending(const UpdaterContext& context);

/**
 * The new version ran long enough: clean up staging. The previous version is kept for a manual
 * rollback unless keep_backup is false (updater.keep_previous_version).
 */
void MarkHealthy(const UpdaterContext& context, bool keep_backup = true);

/** True when a previous version is kept and can be restored. */
bool CanRollback(const UpdaterContext& context, std::string* version = nullptr);

/** Puts the previous version back. The caller restarts the program afterwards. */
std::expected<void, std::string> Rollback(const UpdaterContext& context);

enum class UpdateOutcome { kApplied, kCancelled, kFailed };

struct UpdateRun {
  UpdateOutcome outcome = UpdateOutcome::kFailed;
  std::string error;
};

/**
 * Download, check and swap in one go, for the "Update" button. Setting `cancel` stops the
 * download, and once it is set the swap never starts; a swap that has started always finishes.
 */
UpdateRun DownloadAndApply(const UpdaterContext& context, const CheckResult& check,
                           const std::atomic<bool>& cancel,
                           const std::function<void(uint64_t, uint64_t)>& progress);

/** The last background check, kept so the next start can offer the update without waiting. */
struct CachedCheck {
  int64_t checked_at = 0;  ///< Unix seconds.
  bool available = false;
  std::string version;
  std::string notes;
};

std::optional<CachedCheck> LoadCachedCheck(const UpdaterContext& context);
void SaveCachedCheck(const UpdaterContext& context, const CheckResult& result, int64_t now);
/** True when no check ran in the last `hours` (or the clock went backwards). */
bool CheckIsDue(const UpdaterContext& context, int hours, int64_t now);

/**
 * Whether to offer a cached update at startup: only when update checks are on (a player who turned
 * them off is never asked), something newer was found, and it isn't the version they skipped.
 */
bool ShouldOfferCachedUpdate(const std::optional<CachedCheck>& cached, bool checks_enabled,
                             std::string_view skipped_version);

/** Starts the program again with the given arguments (after an update or rollback). */
bool RestartProgram(const fs::path& exe, const std::vector<std::string>& args);

}  // namespace eatlead::launcher
