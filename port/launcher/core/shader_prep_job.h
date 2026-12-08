// eatlead launcher - the "Preparing shaders" job: rebuild the .xsh, merge the shipped lists,
// write prepared.toml (notes/precompile-interface.md §4, and "Changes from the runtime" 1)
//
// Shaped like InstallJob (a worker thread, atomics for progress, a report), with one difference: it
// never makes anyone wait for its reads. Its thread is detached, so the page's Skip, Quit or closing
// the window go on even if a read from a slow drive has stalled. Cancel waits only for a rename
// already under way (CancelToken); after it returns nothing more is renamed into place and no stamp
// is written, so the next start prepares again.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "install_state.h"
#include "shader_cache.h"
#include "shader_state.h"

namespace eatlead::launcher {

struct ShaderPrepPlan {
  ShaderCachePaths paths;
  InstallKind kind = InstallKind::kCopy;  ///< How to read game_path: a folder, or the disc image.
  fs::path game_path;
  std::string game_manifest;              ///< install.toml manifest_id.
  ShaderBackend backend = ShaderBackend::kD3D12;
  std::string exe_version = EATLEAD_VERSION;
  /** Called on the worker after each step (a recipe or a list). Tests use it to cancel at a known point. */
  std::function<void()> after_step;
};

/** The stamp a prepared cache would carry for this plan (counts and time left empty). */
PreparedStamp ExpectedStamp(const ShaderPrepPlan& plan);
/** True when shaders.state doesn't match the plan: preparation runs before the title starts. */
bool NeedsPreparation(const ShaderPrepPlan& plan);

enum class PrepState { kIdle, kRunning, kDone, kFailed, kCancelled };

struct ShaderPrepReport {
  PrepState state = PrepState::kIdle;
  std::string error;              ///< kFailed: what went wrong. Nothing was stamped.
  uint64_t shaders_rebuilt = 0;
  uint64_t shaders_dropped = 0;
  uint64_t lists_merged = 0;
  uint64_t lists_refused = 0;
  uint64_t records_added = 0;
  std::vector<std::string> log;   ///< One line each, for the game log.
  /** One line for the page, or empty. Never blocks anything. */
  std::string Summary() const;
};

class ShaderPrepJob {
 public:
  explicit ShaderPrepJob(ShaderPrepPlan plan);
  /** Cancels (see Cancel); the worker finishes on its own. */
  ~ShaderPrepJob();
  ShaderPrepJob(const ShaderPrepJob&) = delete;
  ShaderPrepJob& operator=(const ShaderPrepJob&) = delete;

  void Start();
  /** Returns once no rename is under way; from then on the job commits nothing. */
  void Cancel();
  PrepState State() const;
  bool Finished() const;
  uint64_t StepsDone() const;
  uint64_t StepsTotal() const;
  /** Valid once Finished(). */
  ShaderPrepReport Report() const;

 private:
  struct Shared;
  ShaderPrepPlan plan_;
  std::shared_ptr<Shared> shared_;
};

}  // namespace eatlead::launcher
