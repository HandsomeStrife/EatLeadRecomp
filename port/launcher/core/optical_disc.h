// eatlead launcher - notice an Xbox 360 game disc in the PC's own disc drive
//
// A normal PC DVD drive can't read the game on an Xbox 360 disc. It only sees the disc's small
// video partition: an ISO 9660 DVD-Video volume holding the "play this disc on Xbox 360" clip,
// which ends before the game partition starts (0xFD90000 on XGD2, about 254 MB in). Players who
// put their disc in expecting the wizard to read it are told why it can't and what to do instead.
//
// The signature, from what Windows shows of the drive: an optical drive with media, a DVD-Video
// layout (a VIDEO_TS folder), a volume far too small for a film or a game (kMaxVideoPartition),
// and no game executable. A real small DVD-Video (a home video, a DVD single) looks the same, so
// unless the volume label is one 360 discs are known to carry, the message says "if".
//
// Windows mounts an .iso as a virtual DVD drive when it's double-clicked, and the 360 game's .iso
// mounted that way shows exactly the same video partition. That isn't a disc the player has to
// copy: it's the game file itself, open. Such drives are told apart by Windows' own word for them
// (a file-backed virtual bus), and the player is pointed back to the .iso.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "file_io.h"

namespace eatlead::launcher {

/** What one optical drive's volume shows. Gathered by ReadOpticalVolume, classified separately. */
struct OpticalVolume {
  fs::path root;               ///< "D:\" on Windows.
  std::string label;           ///< The volume label: a hint, never the deciding signal.
  uint64_t total_bytes = 0;    ///< The mounted volume's size; 0 when unknown.
  bool has_video_ts = false;   ///< A VIDEO_TS folder at the root (DVD-Video).
  bool has_default_xex = false;  ///< default.xex at the root: the game's files are readable.
  bool file_backed = false;    ///< An image file Windows has mounted, not a disc in a drive.
  fs::path backing_file;       ///< That image file, when Windows says which; may be empty.
};

/**
 * The largest volume that still counts as a 360 video partition. The known ones are about 7 to
 * 390 MB; a film DVD is gigabytes, so 1 GB leaves room either side.
 */
inline constexpr uint64_t kMaxVideoPartition = 1ull << 30;

enum class DriveDisc {
  kNone,
  kXbox360VideoOnly,  ///< An Xbox 360 game disc that this drive can only read the video part of.
  kGameFiles,         ///< The game's files are readable (a flashed drive, or a burned copy).
  kMountedImage,      ///< The 360 game's .iso, mounted as a drive: the player has the file already.
};

DriveDisc ClassifyOpticalVolume(const OpticalVolume& volume);

/** Whether a volume label is one Xbox 360 game discs carry ("XGD2DVD_NTSC" and the like). */
bool IsXboxDiscLabel(const std::string& label);

/** Looks at a mounted volume's root. Reads two directory entries and the volume size, nothing more. */
OpticalVolume ReadOpticalVolume(const fs::path& root);

/**
 * The volumes in the PC's optical drives that have a disc in. Drives without one are skipped
 * without waiting or prompting. Empty off Windows.
 */
std::vector<OpticalVolume> ScanOpticalDrives();

struct DiscInDrive {
  fs::path root;
  DriveDisc kind = DriveDisc::kNone;
  std::string label;
  fs::path backing_file;  ///< kMountedImage: the .iso, when known.

  /** "D:" for the player. */
  std::string DriveName() const;
};

/**
 * The first drive worth a word to the player: an Xbox 360 disc the drive can't read, or the game's
 * .iso mounted as a drive. Nothing when neither.
 */
std::optional<DiscInDrive> FindDiscToExplain(const std::vector<OpticalVolume>& volumes);

/** What the wizard tells the player about it. */
std::string DiscHeadline(const DiscInDrive& disc);
std::string DiscDetail(const DiscInDrive& disc);

}  // namespace eatlead::launcher
