// eatlead launcher - notice an Xbox 360 game disc in the PC's own disc drive

#include "optical_disc.h"

#include <format>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace eatlead::launcher {

DriveDisc ClassifyOpticalVolume(const OpticalVolume& volume) {
  if (volume.has_default_xex) return DriveDisc::kGameFiles;
  // An unknown size proves nothing either way: say nothing rather than guess.
  if (volume.has_video_ts && volume.total_bytes > 0 && volume.total_bytes <= kMaxVideoPartition) {
    return DriveDisc::kXbox360VideoOnly;
  }
  return DriveDisc::kNone;
}

OpticalVolume ReadOpticalVolume(const fs::path& root) {
  OpticalVolume volume;
  volume.root = root;
  std::error_code ec;
  // Windows names are case-insensitive; elsewhere a disc's names are upper case.
  volume.has_video_ts = fs::is_directory(root / "VIDEO_TS", ec);
  volume.has_default_xex = fs::is_regular_file(root / "default.xex", ec);
  const fs::space_info space = fs::space(root, ec);
  if (!ec && space.capacity != static_cast<std::uintmax_t>(-1)) volume.total_bytes = space.capacity;
  return volume;
}

std::vector<OpticalVolume> ScanOpticalDrives() {
  std::vector<OpticalVolume> volumes;
#ifdef _WIN32
  // No "insert a disc" box for an empty drive.
  DWORD old_mode = 0;
  SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &old_mode);
  const DWORD drives = GetLogicalDrives();
  for (int i = 0; i < 26; ++i) {
    if (!(drives & (1u << i))) continue;
    const wchar_t root[] = {static_cast<wchar_t>(L'A' + i), L':', L'\\', 0};
    if (GetDriveTypeW(root) != DRIVE_CDROM) continue;
    // Fails at once (not ready) with no disc in, so empty drives never spin anything up.
    wchar_t label[MAX_PATH + 1] = {};
    if (!GetVolumeInformationW(root, label, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0)) continue;
    OpticalVolume volume = ReadOpticalVolume(fs::path(root));
    volume.label = PathToUtf8(fs::path(label));
    volumes.push_back(std::move(volume));
  }
  SetThreadErrorMode(old_mode, nullptr);
#endif
  return volumes;
}

std::string DiscInDrive::DriveName() const {
  std::string name = PathToUtf8(root.root_name());
  return name.empty() ? PathToUtf8(root) : name;
}

std::optional<DiscInDrive> FindUnreadableXboxDisc(const std::vector<OpticalVolume>& volumes) {
  for (const OpticalVolume& volume : volumes) {
    if (ClassifyOpticalVolume(volume) == DriveDisc::kXbox360VideoOnly) {
      return DiscInDrive{volume.root, DriveDisc::kXbox360VideoOnly};
    }
  }
  return std::nullopt;
}

std::string UnreadableDiscHeadline(const DiscInDrive& disc) {
  return std::format("The disc in drive {} looks like an Xbox 360 game disc. A PC can't read it.",
                     disc.DriveName());
}

std::string UnreadableDiscDetail() {
  return "Ordinary PC disc drives can only see the short \"play this disc on Xbox 360\" video on it, "
         "not the game. You need a copy of your disc saved as an .iso file instead. \"How do I get "
         "my game file?\" below explains how people make one.";
}

}  // namespace eatlead::launcher
