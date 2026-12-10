// eatlead launcher - where the launcher's window goes while the wizard and other screens show
//
// The launcher's screens draw in the game's window, which the player's settings usually make
// fullscreen. A fullscreen window has nowhere to drop a file onto, so the screens use an ordinary
// window, sized here and centred on the display's work area (the screen minus the taskbar).

#pragma once

namespace eatlead::launcher {

/** A rectangle in the window system's coordinates. */
struct WindowRect {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;

  bool operator==(const WindowRect&) const = default;
};

/** The title bar and frame around a window's client area. */
struct WindowBorders {
  int top = 0;
  int left = 0;
  int bottom = 0;
  int right = 0;
};

/**
 * The launcher's client size in logical pixels (100% display scaling). The screens are laid out
 * for 720 lines, so this is the size at which they draw at their natural scale.
 */
inline constexpr int kLauncherLogicalWidth = 1000;
inline constexpr int kLauncherLogicalHeight = 720;

/**
 * The client rectangle for the launcher's window: the logical size times the display scale, made
 * smaller where that and its frame don't fit in the work area, and centred there with its frame.
 *
 * @param work_area The display's usable area, in window coordinates.
 * @param scale Window coordinates per logical pixel; anything not positive and finite counts as 1.
 * @param borders The frame around the client area, in window coordinates.
 */
WindowRect LauncherWindowRect(const WindowRect& work_area, double scale, const WindowBorders& borders,
                              int logical_width = kLauncherLogicalWidth,
                              int logical_height = kLauncherLogicalHeight);

}  // namespace eatlead::launcher
