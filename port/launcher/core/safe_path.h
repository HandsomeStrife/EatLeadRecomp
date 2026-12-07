// eatlead launcher - relative paths from untrusted places (disc images, journals, manifests)

#pragma once

#include <optional>
#include <string_view>

#include "file_io.h"

namespace eatlead::launcher {

/**
 * True for a file or folder name that is safe on every platform: not empty, not "." or "..", no
 * '/', '\', ':', '<', '>', '"', '|', '?', '*' or control characters, no trailing dot or space, and
 * not a Windows device name (CON, PRN, AUX, NUL, COM1-9, LPT1-9, with or without an extension).
 */
bool IsSafeName(std::string_view name);

/** True for a name a disc image may hold at all: not empty, ".", "..", and no '/', '\\' or control characters. */
bool IsReadableName(std::string_view name);

/**
 * Whether a click that ImGui missed (press and release between two frames) counts on an item.
 * Ordinary items take it when they are under the pointer now, so a quick move-and-click works.
 * Destructive items also need the pointer to have rested on them in the previous frame, so a stray
 * release can't land on, say, "Yes, delete" that has just appeared under the pointer.
 */
bool AcceptMissedClick(bool hovered_now, bool hovered_previous_frame, bool destructive);

/** True for a '/'-separated relative path whose every component is IsSafeName. */
bool IsSafeRelativePath(std::string_view path);

/**
 * root / path, or nothing when the path isn't IsSafeRelativePath or the joined path doesn't stay
 * inside root (std::filesystem's operator/ replaces the left side for "C:x" or "/x").
 */
std::optional<fs::path> ContainedPath(const fs::path& root, std::string_view path);

}  // namespace eatlead::launcher
