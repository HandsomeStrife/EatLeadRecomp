// eatlead launcher - look for the player's disc image in the usual places

#pragma once

#include <atomic>
#include <optional>
#include <vector>

#include "disc_manifest.h"
#include "file_io.h"

namespace eatlead::launcher {

/** Downloads, Desktop and Documents (the Known Folders on Windows, XDG/home on Linux). */
std::vector<fs::path> DefaultSearchFolders();

/**
 * .iso files of at least min_size in the folders and their subfolders down to `depth` levels,
 * newest first. Hidden and system folders are skipped, and the scan stops after `max_files`
 * directory entries so a huge Documents folder can't stall the wizard.
 */
std::vector<fs::path> FindDiscImages(const std::vector<fs::path>& folders, int depth = 2,
                                     uint64_t min_size = 1ull << 30, size_t max_files = 20000);

/** The first image that probes as this game, or nothing. Stops early when `cancel` is set. */
std::optional<fs::path> FindGame(const std::vector<fs::path>& candidates, const DiscManifest& manifest,
                                 const std::atomic<bool>* cancel = nullptr);

}  // namespace eatlead::launcher
