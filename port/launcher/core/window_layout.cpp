// eatlead launcher - where the launcher's window goes

#include "window_layout.h"

#include <algorithm>
#include <cmath>

namespace eatlead::launcher {

namespace {

/** The client length along one axis: scaled, then no more than the work area leaves after the frame. */
int ClientLength(int logical, double scale, int work, int frame) {
  const double wanted = std::round(static_cast<double>(std::max(logical, 1)) * scale);
  const int room = std::max(work - frame, 1);
  return static_cast<int>(std::clamp(wanted, 1.0, static_cast<double>(room)));
}

/** Where the client area starts so the window, frame included, sits in the middle of the work area. */
int ClientStart(int work_start, int work, int client, int frame_before, int frame_after) {
  const int outer = client + frame_before + frame_after;
  // A window that can't fit at all keeps its title bar on screen.
  return work_start + std::max((work - outer) / 2, 0) + frame_before;
}

}  // namespace

WindowRect LauncherWindowRect(const WindowRect& work_area, double scale, const WindowBorders& borders,
                              int logical_width, int logical_height) {
  if (!(scale > 0.0) || !std::isfinite(scale)) scale = 1.0;
  WindowRect rect;
  rect.width = ClientLength(logical_width, scale, work_area.width, borders.left + borders.right);
  rect.height = ClientLength(logical_height, scale, work_area.height, borders.top + borders.bottom);
  rect.x = ClientStart(work_area.x, work_area.width, rect.width, borders.left, borders.right);
  rect.y = ClientStart(work_area.y, work_area.height, rect.height, borders.top, borders.bottom);
  return rect;
}

}  // namespace eatlead::launcher
