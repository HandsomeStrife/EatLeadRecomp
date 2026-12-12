// eatlead launcher - the game's own icon, read from the player's disc, for their shortcuts
//
// The title image in default.xex (XDBF image 0x8000, a PNG) is what the Xbox dashboard shows. The
// game wraps it in a one-image .ico at %LOCALAPPDATA%\EatLeadRecomp\title.ico and points the
// installer's shortcuts at it (notes/app-icon.md). That file is the publisher's artwork from the
// player's own disc: it is written only on their PC and never goes into the repo, a release, an
// update or a problem report.

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "paths.h"

namespace eatlead::launcher {

inline constexpr std::string_view kTitleIconName = "title.ico";

/**
 * Where the disc icon goes, or empty in portable mode (a folder people zip up and pass around) and
 * under Recomp Launcher (no installer shortcuts): empty means the shortcuts are left alone.
 */
fs::path TitleIconPath(const LauncherPaths& paths);

struct PngSize {
  uint32_t width = 0;
  uint32_t height = 0;
};

/** The size from a PNG's IHDR, or nothing when the bytes don't start like a PNG. */
std::optional<PngSize> ReadPngSize(std::span<const uint8_t> png);

/**
 * A .ico holding the PNG as its only image (Windows reads PNG icons since Vista): a 6-byte header,
 * one 16-byte directory entry, then the PNG unchanged. Nothing for bytes that aren't a PNG, an
 * image larger than 256 px (an entry can't say so) or one over 1 MB.
 */
std::optional<std::vector<uint8_t>> WrapPngAsIco(std::span<const uint8_t> png);

enum class IconWrite { kWritten, kUnchanged, kFailed };

/**
 * Writes the file only when it is missing or holds other bytes, so a start doesn't touch it.
 * kFailed puts the reason in error when given.
 */
IconWrite WriteIconIfChanged(const fs::path& path, std::span<const uint8_t> ico, std::string* error = nullptr);

}  // namespace eatlead::launcher
