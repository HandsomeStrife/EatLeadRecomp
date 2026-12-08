// eatlead launcher - the "Optimising shaders" screen over a held title launch
//
// notes/precompile-interface.md. With gpu.xenos.precompile_hold_title the SDK creates the stored
// pipeline list while the title's main thread waits. Created right after LaunchTitle, this:
//   - compares warm.toml with this launch to find out whether the driver's compile is cold, and why;
//   - shows the screen while the title is held (at once when cold, after 0.5 s otherwise), with
//     progress and a Skip button that starts the title now;
//   - releases a hold the SDK never started, so the player can't get stuck behind it;
//   - writes warm.toml once creation reaches kDone, even after Skip.

#pragma once

#include <memory>

namespace rex::app {
class TitleApp;
}

namespace eatlead::launcher {

class PrecompileRuntime {
 public:
  /** Call right after LaunchTitle succeeded, on the thread that runs the app. */
  explicit PrecompileRuntime(rex::app::TitleApp& app);
  /**
   * Asks the watcher to stop, without waiting. Call before the app shuts down: a pad read on the
   * watcher may be waiting for the UI thread, and Shutdown is what lets it finish.
   */
  void RequestStop();
  /** Joins the watcher and removes the screen. After Shutdown. */
  ~PrecompileRuntime();

  PrecompileRuntime(const PrecompileRuntime&) = delete;
  PrecompileRuntime& operator=(const PrecompileRuntime&) = delete;

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace eatlead::launcher
