// eatlead launcher - the game window's icon. See window_icon.h.

#include "window_icon.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace eatlead::launcher {

#ifdef _WIN32

namespace {

// The icons this file set, destroyed once the window holds others. The window's thread only.
HICON g_big = nullptr;
HICON g_small = nullptr;

void Replace(HWND window, HICON big_icon, HICON small_icon) {
  SendMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big_icon));
  SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small_icon));
  if (g_big) DestroyIcon(g_big);
  if (g_small) DestroyIcon(g_small);
  g_big = big_icon;
  g_small = small_icon;
}

}  // namespace

bool SetWindowIconFromPng(void* hwnd, const std::vector<uint8_t>& png) {
  const HWND window = static_cast<HWND>(hwnd);
  if (!window || png.empty()) return false;
  const UINT dpi = GetDpiForWindow(window);
  // CreateIconFromResourceEx reads a PNG as an icon image (Vista and later); 0x00030000 is the
  // icon format version it asks for.
  auto make = [&](int metric) {
    const int side = GetSystemMetricsForDpi(metric, dpi ? dpi : USER_DEFAULT_SCREEN_DPI);
    return CreateIconFromResourceEx(const_cast<PBYTE>(png.data()), static_cast<DWORD>(png.size()), TRUE,
                                    0x00030000, side, side, LR_DEFAULTCOLOR);
  };
  const HICON big_icon = make(SM_CXICON);
  const HICON small_icon = make(SM_CXSMICON);
  if (!big_icon || !small_icon) {
    if (big_icon) DestroyIcon(big_icon);
    if (small_icon) DestroyIcon(small_icon);
    return false;
  }
  Replace(window, big_icon, small_icon);
  return true;
}

void ResetWindowIcon(void* hwnd) {
  // A null icon removes the window's own, and the class icon shows again.
  if (hwnd) Replace(static_cast<HWND>(hwnd), nullptr, nullptr);
}

#else

bool SetWindowIconFromPng(void*, const std::vector<uint8_t>&) {
  return false;
}

void ResetWindowIcon(void*) {}

#endif

}  // namespace eatlead::launcher
