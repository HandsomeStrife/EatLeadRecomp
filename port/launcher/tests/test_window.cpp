// eatlead launcher tests - the launcher's window: size, display scaling and the work area

#include <limits>

#include "core/window_layout.h"
#include "test.h"

using namespace eatlead::launcher;

namespace {

// A 1920x1080 display with a 48-line taskbar at the bottom, and Windows 11's frame at 100%.
constexpr WindowRect kWork1080{0, 0, 1920, 1032};
constexpr WindowBorders kFrame{31, 8, 8, 8};

/** The window, frame included, lies inside the work area. */
bool Inside(const WindowRect& client, const WindowBorders& frame, const WindowRect& work) {
  return client.x - frame.left >= work.x && client.y - frame.top >= work.y &&
         client.x + client.width + frame.right <= work.x + work.width &&
         client.y + client.height + frame.bottom <= work.y + work.height;
}

}  // namespace

TEST(window_natural_size_at_100_percent) {
  const WindowRect rect = LauncherWindowRect(kWork1080, 1.0, kFrame);
  CHECK_EQ(rect.width, kLauncherLogicalWidth);
  CHECK_EQ(rect.height, kLauncherLogicalHeight);
  CHECK(Inside(rect, kFrame, kWork1080));
}

TEST(window_centred_with_its_frame) {
  const WindowRect rect = LauncherWindowRect(kWork1080, 1.0, kFrame);
  // Outer 1016 x 759 in 1920 x 1032: 452 to the left, 136 above (rounded down).
  CHECK_EQ(rect.x, 452 + kFrame.left);
  CHECK_EQ(rect.y, 136 + kFrame.top);
  const int left_gap = rect.x - kFrame.left - kWork1080.x;
  const int right_gap = kWork1080.width - (rect.x + rect.width + kFrame.right);
  CHECK(left_gap - right_gap >= 0 && left_gap - right_gap <= 1);
}

TEST(window_scales_with_display_scaling) {
  // 4K at 150%: window coordinates are pixels on Windows, so the window grows by half.
  const WindowRect work{0, 0, 3840, 2088};
  const WindowBorders frame{45, 11, 11, 11};
  const WindowRect rect = LauncherWindowRect(work, 1.5, frame);
  CHECK_EQ(rect.width, 1500);
  CHECK_EQ(rect.height, 1080);
  CHECK(Inside(rect, frame, work));
}

TEST(window_clamped_to_a_small_work_area) {
  // A 1366x768 laptop at 125%: 1250x900 doesn't fit in 1366x720, frame included.
  const WindowRect work{0, 0, 1366, 720};
  const WindowBorders frame{39, 10, 10, 10};
  const WindowRect rect = LauncherWindowRect(work, 1.25, frame);
  CHECK_EQ(rect.width, 1250);
  CHECK_EQ(rect.height, 720 - 39 - 10);
  CHECK(Inside(rect, frame, work));
  CHECK_EQ(rect.y, frame.top);  // Fills the height exactly: the title bar is at the very top.
}

TEST(window_clamped_in_width_too) {
  const WindowRect work{0, 0, 900, 1000};
  const WindowRect rect = LauncherWindowRect(work, 1.0, kFrame);
  CHECK_EQ(rect.width, 900 - 16);
  CHECK_EQ(rect.height, kLauncherLogicalHeight);
  CHECK(Inside(rect, kFrame, work));
}

TEST(window_on_a_second_display) {
  // A display left of the main one, with its taskbar on top: negative x, work area below y = 40.
  const WindowRect work{-2560, 40, 2560, 1400};
  const WindowRect rect = LauncherWindowRect(work, 1.0, kFrame);
  CHECK(Inside(rect, kFrame, work));
  CHECK(rect.x < 0);
  CHECK(rect.y > 40);
}

TEST(window_bad_scale_counts_as_100_percent) {
  for (double scale : {0.0, -2.0, std::numeric_limits<double>::quiet_NaN(),
                       std::numeric_limits<double>::infinity()}) {
    const WindowRect rect = LauncherWindowRect(kWork1080, scale, kFrame);
    CHECK_EQ(rect.width, kLauncherLogicalWidth);
    CHECK_EQ(rect.height, kLauncherLogicalHeight);
  }
}

TEST(window_tiny_work_area_keeps_title_bar_on_screen) {
  // Smaller than the frame itself: still a window, and its top-left corner stays reachable.
  const WindowRect work{100, 50, 10, 20};
  const WindowRect rect = LauncherWindowRect(work, 1.0, kFrame);
  CHECK(rect.width >= 1 && rect.height >= 1);
  CHECK_EQ(rect.x, 100 + kFrame.left);
  CHECK_EQ(rect.y, 50 + kFrame.top);
}

TEST(window_rounds_to_the_nearest_pixel) {
  // 1000 x 1.0006 is 1000.6: 1001 wide, not cut down to 1000; 720 x 1.0006 is 720.43: 720 high.
  const WindowRect rect = LauncherWindowRect(kWork1080, 1.0006, kFrame);
  CHECK_EQ(rect.width, 1001);
  CHECK_EQ(rect.height, 720);
}
