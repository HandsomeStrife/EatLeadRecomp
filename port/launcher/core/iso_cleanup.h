// eatlead launcher - deleting the player's disc image after a verified install, if they ask
//
// Once every file is copied and checked, nothing reads the .iso again: the game, shader
// preparation, re-checks and updates all use the installed files. Only a reinstall or repair
// needs it, and the page says so. The wizard offers (unticked) to delete it; this file does the
// careful part: it deletes nothing but the one file the install came from, and only after
// checking that file is still the very one that was installed from.

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "file_io.h"

namespace eatlead::launcher {

/** Which file the install came from, taken when it was first opened. */
struct IsoIdentity {
  fs::path path;            ///< Absolute.
  uint64_t size = 0;
  std::string root_stamp;   ///< The hash of its XDVDFS root directory (DiscImageSource::RootStamp).
  int64_t write_time = 0;   ///< FileStamp when it was opened.
};

/** Everything about an image that identifies it now; nothing when it isn't one. */
std::optional<IsoIdentity> IdentifyIso(const fs::path& path);

/**
 * Empty when the file at identity.path is still the same one (size, last change and root
 * directory hash all as they were); otherwise why it isn't, for the log. A different file with
 * the same size, the same last-write time and the same root directory isn't told apart; telling
 * it apart would take reading all 7 GB again, and in practice such a file is another copy of the
 * same disc.
 */
std::string WhyNotSameIso(const IsoIdentity& identity);

enum class RecycleOutcome {
  kRecycled,       ///< In the Recycle Bin: the player can get it back.
  kNotRecyclable,  ///< Too big for the bin, or a drive without one. Nothing was deleted.
  kFailed,         ///< Nothing was deleted (in use, no permission...).
};

struct RecycleResult {
  RecycleOutcome outcome = RecycleOutcome::kFailed;
  std::string error;
  /** False when the file was never handed to the Recycle Bin (a check before it refused). */
  bool touched = true;
  /** The installed files couldn't all be flushed to the disk: a drive problem, not the image's. */
  bool disk_problem = false;
};

/** How a file is removed. The wizard uses the system's; tests count the calls. */
struct IsoRemover {
  /** Moves one file to the Recycle Bin, and never deletes it outright instead. */
  std::function<RecycleResult(const fs::path&)> recycle;
  /** Deletes one file for good. Returns an error, or empty on success. */
  std::function<std::string(const fs::path&)> remove;
};

/** A volume's Recycle Bin settings, as Explorer keeps them per drive. */
struct RecycleBinLimits {
  uint64_t max_bytes = 0;       ///< The largest a file may be and still go to the bin.
  bool nuke_on_delete = false;  ///< "Don't move files to the Recycle Bin".
};

/**
 * Whether a file of this size can go to a bin with these settings. Told to recycle anything
 * bigger, the shell deletes it for good instead, so this is decided before asking it.
 */
bool FitsRecycleBin(uint64_t file_size, const std::optional<RecycleBinLimits>& limits);

/** The system's Recycle Bin (Windows) and file deletion. Off Windows nothing is recyclable. */
IsoRemover SystemIsoRemover();

}  // namespace eatlead::launcher
