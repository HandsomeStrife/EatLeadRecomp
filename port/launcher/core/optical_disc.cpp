// eatlead launcher - notice an Xbox 360 game disc in the PC's own disc drive

#include "optical_disc.h"

#include <algorithm>
#include <cctype>
#include <format>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winioctl.h>
#include <virtdisk.h>
#endif

namespace eatlead::launcher {

DriveDisc ClassifyOpticalVolume(const OpticalVolume& volume) {
  if (volume.has_default_xex) return DriveDisc::kGameFiles;
  // An unknown size proves nothing either way: say nothing rather than guess.
  if (volume.has_video_ts && volume.total_bytes > 0 && volume.total_bytes <= kMaxVideoPartition) {
    // The same layout from an image file Windows mounted: the player is holding the .iso already.
    return volume.file_backed ? DriveDisc::kMountedImage : DriveDisc::kXbox360VideoOnly;
  }
  return DriveDisc::kNone;
}

bool IsXboxDiscLabel(const std::string& label) {
  std::string upper = label;
  std::ranges::transform(upper, upper.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return upper.starts_with("XGD");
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

#ifdef _WIN32
namespace {

/**
 * Whether a drive is an image file Windows mounted (double-clicking an .iso does that), and which
 * file when Windows says. Asks the drive's driver, which answers without touching the media.
 */
void ReadMount(wchar_t letter, OpticalVolume& volume) {
  const wchar_t device[] = {L'\\', L'\\', L'.', L'\\', letter, L':', 0};
  // No access rights asked for: only questions about the device, nothing read from it.
  const HANDLE drive = CreateFileW(device, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                   OPEN_EXISTING, 0, nullptr);
  if (drive == INVALID_HANDLE_VALUE) return;
  STORAGE_PROPERTY_QUERY query = {};
  query.PropertyId = StorageDeviceProperty;
  query.QueryType = PropertyStandardQuery;
  alignas(STORAGE_DEVICE_DESCRIPTOR) BYTE descriptor[1024] = {};
  DWORD got = 0;
  if (DeviceIoControl(drive, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), descriptor, sizeof(descriptor),
                      &got, nullptr) &&
      got >= offsetof(STORAGE_DEVICE_DESCRIPTOR, BusType) + sizeof(STORAGE_BUS_TYPE)) {
    volume.file_backed = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(descriptor)->BusType ==
                         BusTypeFileBackedVirtual;
  }
  if (volume.file_backed) {
    // The backing file: the volume it's on, and its path there.
    alignas(STORAGE_DEPENDENCY_INFO) BYTE info[4096] = {};
    auto* dependency = reinterpret_cast<STORAGE_DEPENDENCY_INFO*>(info);
    dependency->Version = STORAGE_DEPENDENCY_INFO_VERSION_2;
    ULONG used = 0;
    // Without HOST_VOLUMES Windows answers with no entries for a mounted .iso (seen on Dan's PC).
    if (GetStorageDependencyInformation(drive, GET_STORAGE_DEPENDENCY_FLAG_HOST_VOLUMES, sizeof(info), dependency,
                                        &used) ==
            ERROR_SUCCESS &&
        dependency->NumberEntries > 0) {
      const STORAGE_DEPENDENCY_INFO_TYPE_2& entry = dependency->Version2Entries[0];
      wchar_t names[1024] = {};
      DWORD length = 0;
      // The volume comes as "\\?\Volume{GUID}", which the lookup only takes with a closing backslash.
      std::wstring host = entry.HostVolumeName ? entry.HostVolumeName : L"";
      if (!host.empty() && host.back() != L'\\') host += L'\\';
      if (!host.empty() && entry.DependentVolumeRelativePath &&
          GetVolumePathNamesForVolumeNameW(host.c_str(), names, 1024, &length) && names[0]) {
        // "D:\" and "\games\Eat Lead.iso"; the first of the volume's names is enough.
        std::wstring relative = entry.DependentVolumeRelativePath;
        while (!relative.empty() && relative.front() == L'\\') relative.erase(0, 1);
        const fs::path file = fs::path(names) / relative;
        std::error_code ec;
        if (!relative.empty() && fs::is_regular_file(file, ec)) volume.backing_file = file;
      }
    }
  }
  CloseHandle(drive);
}

}  // namespace
#endif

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
    ReadMount(static_cast<wchar_t>(L'A' + i), volume);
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

std::optional<DiscInDrive> FindDiscToExplain(const std::vector<OpticalVolume>& volumes) {
  for (const OpticalVolume& volume : volumes) {
    const DriveDisc kind = ClassifyOpticalVolume(volume);
    if (kind == DriveDisc::kXbox360VideoOnly || kind == DriveDisc::kMountedImage) {
      return DiscInDrive{volume.root, kind, volume.label, volume.backing_file};
    }
  }
  return std::nullopt;
}

std::string DiscHeadline(const DiscInDrive& disc) {
  if (disc.kind == DriveDisc::kMountedImage) {
    return std::format("Your game file is open as drive {}. That's fine.", disc.DriveName());
  }
  // A small home-video DVD has the same layout, so only a 360 disc's own label makes it certain.
  if (IsXboxDiscLabel(disc.label)) {
    return std::format("The disc in drive {} is an Xbox 360 game disc. A PC can't read it.", disc.DriveName());
  }
  return std::format("If the disc in drive {} is your Xbox 360 game disc, a PC can't read it.", disc.DriveName());
}

std::string DiscDetail(const DiscInDrive& disc) {
  if (disc.kind == DriveDisc::kMountedImage) {
    return "Choose the .iso file itself, or drop it here. You don't need to open it first.";
  }
  return "Ordinary PC disc drives can only see the short \"play this disc on Xbox 360\" video on it, "
         "not the game. You need a copy of your disc saved as an .iso file instead. \"How do I get "
         "my game file?\" below explains how people make one.";
}

}  // namespace eatlead::launcher
