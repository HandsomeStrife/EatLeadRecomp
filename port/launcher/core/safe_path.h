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

/** True for a '/'-separated relative path whose every component is IsSafeName. */
bool IsSafeRelativePath(std::string_view path);

/**
 * root / path, or nothing when the path isn't IsSafeRelativePath or the joined path doesn't stay
 * inside root (std::filesystem's operator/ replaces the left side for "C:x" or "/x").
 */
std::optional<fs::path> ContainedPath(const fs::path& root, std::string_view path);

}  // namespace eatlead::launcher
