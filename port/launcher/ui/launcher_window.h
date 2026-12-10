// eatlead launcher - an ordinary window for the launcher's screens
//
// The update prompt, install wizard and shader preparation draw in the game's own window. The
// player's settings usually make that window fullscreen, which leaves nowhere to drag a disc
// image onto. LauncherWindow makes it a normal, centred, movable window while a launcher screen
// shows, and gives it back in the mode the player's settings ask for before the title launches.
//
// The invariant both halves keep: once Restore has run, the window is fullscreen exactly when
// ui.fullscreen says so, and nothing the launcher changed is left in the player's settings.

#pragma once

#include <optional>

#include <rex/ui/ui_system.h>

#include "core/window_layout.h"

namespace eatlead::launcher {

class LauncherWindow {
 public:
  explicit LauncherWindow(rex::ui::IUISystem& ui) : ui_(ui) {}
  LauncherWindow(const LauncherWindow&) = delete;
  LauncherWindow& operator=(const LauncherWindow&) = delete;

  /**
   * Before the window opens (from Configure): open it windowed when a launcher screen is certain
   * to show first, so a first start doesn't flash fullscreen. A ui.fullscreen from the config
   * file or command line still wins. Restore undoes it.
   */
  static void OpenWindowed(rex::ui::IUISystem& ui);

  /** Makes the window an ordinary centred window. Does nothing when already done, or headless. */
  void Show();

  /**
   * Puts the window back the way the player's settings say. Call it before the title launches;
   * after shutdown there is no window to put back. Safe to call more than once.
   */
  void Restore();

 private:
  rex::ui::IUISystem& ui_;
  bool shown_ = false;
  bool was_maximized_ = false;
  /** The player's own windowed position and size, when the window started out windowed. */
  std::optional<WindowRect> previous_;
};

}  // namespace eatlead::launcher
