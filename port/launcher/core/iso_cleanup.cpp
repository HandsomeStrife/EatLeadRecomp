// eatlead launcher - deleting the player's disc image after a verified install, if they ask

#include "iso_cleanup.h"

#include <format>

#include "game_source.h"
#include "install_state.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <shlobj.h>
#endif

namespace eatlead::launcher {

std::optional<IsoIdentity> IdentifyIso(const fs::path& path) {
  std::error_code ec;
  const fs::path absolute = fs::absolute(path, ec);
  if (ec || !fs::is_regular_file(absolute, ec)) return std::nullopt;
  auto image = DiscImageSource::Open(absolute);
  if (!image) return std::nullopt;
  IsoIdentity identity;
  identity.path = absolute;
  identity.size = (*image)->ImageSize();
  identity.root_stamp = (*image)->RootStamp();
  identity.write_time = FileStamp(absolute);
  return identity;
}  // The image closes here: nothing keeps the file open.

std::string WhyNotSameIso(const IsoIdentity& identity) {
  if (identity.path.empty() || identity.root_stamp.empty()) return "nothing recorded about the file";
  std::error_code ec;
  if (!fs::is_regular_file(identity.path, ec)) return "it isn't there any more";
  const uint64_t size = fs::file_size(identity.path, ec);
  if (ec || size != identity.size) return "its size changed";
  if (FileStamp(identity.path) != identity.write_time) return "it was changed since";
  const std::optional<IsoIdentity> now = IdentifyIso(identity.path);
  if (!now) return "it can't be read as a disc image";
  if (now->size != identity.size || now->root_stamp != identity.root_stamp) return "its contents changed";
  return {};
}

#ifdef _WIN32
namespace {

/**
 * The Recycle Bin settings Windows keeps for the volume holding path (Explorer's per-drive
 * "Custom size" and "Don't move files to the Recycle Bin"), or nothing when they can't be read.
 */
std::optional<RecycleBinLimits> ReadRecycleBinLimits(const fs::path& path) {
  wchar_t volume[MAX_PATH] = {};
  if (!GetVolumeNameForVolumeMountPointW(path.root_path().c_str(), volume, MAX_PATH)) return std::nullopt;
  // "\\?\Volume{GUID}\" -> "{GUID}".
  std::wstring guid(volume);
  const size_t open = guid.find(L'{'), close = guid.find(L'}');
  if (open == std::wstring::npos || close == std::wstring::npos || close < open) return std::nullopt;
  guid = guid.substr(open, close - open + 1);
  const std::wstring key =
      L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\BitBucket\\Volume\\" + guid;
  DWORD max_mb = 0, nuke = 0, size = sizeof(DWORD);
  if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"MaxCapacity", RRF_RT_REG_DWORD, nullptr, &max_mb, &size) !=
      ERROR_SUCCESS) {
    return std::nullopt;
  }
  size = sizeof(DWORD);
  if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"NukeOnDelete", RRF_RT_REG_DWORD, nullptr, &nuke, &size) !=
      ERROR_SUCCESS) {
    nuke = 0;
  }
  return RecycleBinLimits{static_cast<uint64_t>(max_mb) << 20, nuke != 0};
}

RecycleResult RecycleWithShell(const fs::path& path) {
  RecycleResult result;
  // Only fixed local drives have a Recycle Bin; a USB stick or network share deletes outright.
  const std::wstring root = path.root_path().wstring();
  if (root.size() < 3 || GetDriveTypeW(root.c_str()) != DRIVE_FIXED) {
    result.outcome = RecycleOutcome::kNotRecyclable;
    return result;
  }
  // Decided here, before anything is touched: told to recycle a file bigger than the bin allows,
  // the shell deletes it for good without a word (tested on Dan's PC with a 4 TB sparse dummy;
  // a progress sink's PreDeleteItem didn't see it coming).
  std::error_code ec;
  const uint64_t file_size = fs::file_size(path, ec);
  if (ec || !FitsRecycleBin(file_size, ReadRecycleBinLimits(path))) {
    result.outcome = RecycleOutcome::kNotRecyclable;
    return result;
  }
  // Its own apartment: this runs on a worker thread, never the game window's.
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  if (FAILED(com)) {
    result.error = "Windows couldn't start the file operation";
    return result;
  }
  IFileOperation* operation = nullptr;
  IShellItem* item = nullptr;
  HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&operation));
  if (SUCCEEDED(hr)) {
    // FOF_WANTNUKEWARNING is the last line: should the shell still decide to delete for good, it
    // asks the player itself rather than doing it silently.
    hr = operation->SetOperationFlags(FOF_ALLOWUNDO | FOFX_RECYCLEONDELETE | FOF_NOCONFIRMATION |
                                      FOF_WANTNUKEWARNING | FOF_SILENT | FOF_NOERRORUI);
  }
  if (SUCCEEDED(hr)) hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item));
  if (SUCCEEDED(hr)) hr = operation->DeleteItem(item, nullptr);
  if (SUCCEEDED(hr)) hr = operation->PerformOperations();
  BOOL aborted = FALSE;
  if (operation) operation->GetAnyOperationsAborted(&aborted);
  if (item) item->Release();
  if (operation) operation->Release();
  CoUninitialize();
  if (SUCCEEDED(hr) && !aborted && !fs::exists(path, ec)) {
    result.outcome = RecycleOutcome::kRecycled;
  } else if (fs::exists(path, ec)) {
    result.error = std::format("Windows said {:#010x}", static_cast<uint32_t>(hr));
  } else {
    result.error = "Windows removed it, but not as asked";
  }
  return result;
}

}  // namespace
#endif

bool FitsRecycleBin(uint64_t file_size, const std::optional<RecycleBinLimits>& limits) {
  // Unknown settings count as "won't fit": the player is asked, and nothing goes unannounced.
  return limits && !limits->nuke_on_delete && file_size <= limits->max_bytes;
}

IsoRemover SystemIsoRemover() {
  IsoRemover remover;
#ifdef _WIN32
  remover.recycle = RecycleWithShell;
#else
  remover.recycle = [](const fs::path&) { return RecycleResult{RecycleOutcome::kNotRecyclable, {}}; };
#endif
  remover.remove = [](const fs::path& path) -> std::string {
    std::error_code ec;
    if (!fs::remove(path, ec) || ec) return ec ? ec.message() : std::string("it wasn't there");
    return {};
  };
  return remover;
}

}  // namespace eatlead::launcher
