// eatlead launcher - the game window's icon from a PNG (the disc icon, title_icon.h)
//
// C++17 and Win32 only, like shortcut_icon.h, so it builds with an older MinGW and runs under Wine
// (tests/shortcut_icon_wine_test.sh).

#pragma once

#include <cstdint>
#include <vector>

namespace eatlead::launcher {

/**
 * Sets the window's big and small icons (title bar, taskbar button, Alt+Tab) from a PNG, sized for
 * the window's DPI. False when Windows can't read the PNG, leaving the icons as they were. Call on
 * the window's thread. Always false when not on Windows.
 */
bool SetWindowIconFromPng(void* hwnd, const std::vector<uint8_t>& png);

/**
 * Takes those icons off again, so the window shows its class icon: icon 1 of eatlead.exe, which
 * SDL registers the window class with. Does nothing when not on Windows.
 */
void ResetWindowIcon(void* hwnd);

}  // namespace eatlead::launcher
