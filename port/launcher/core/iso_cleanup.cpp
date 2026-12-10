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
 * The volume that really holds path, as "\\?\Volume{GUID}\", even when a folder on the way is a
 * mounted disk, a junction or a symbolic link (the drive letter would name another volume).
 */
std::optional<std::wstring> RealVolume(const fs::path& path) {
  const HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return std::nullopt;
  wchar_t final_path[32768] = {};
  const DWORD length = GetFinalPathNameByHandleW(file, final_path, 32768, VOLUME_NAME_GUID | FILE_NAME_NORMALIZED);
  CloseHandle(file);
  if (length == 0 || length >= 32768) return std::nullopt;
  std::wstring volume(final_path, length);
  const size_t end = volume.find(L'}');
  if (!volume.starts_with(L"\\\\?\\Volume{") || end == std::wstring::npos) return std::nullopt;
  return volume.substr(0, end + 1) + L"\\";
}

/** True when a group policy decides about the Recycle Bin: then this doesn't guess. */
bool RecycleBinPolicySet() {
  for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
    for (const wchar_t* name : {L"NoRecycleFiles", L"RecycleBinSize"}) {
      DWORD value = 0, size = sizeof(DWORD);
      if (RegGetValueW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", name,
                       RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS) {
        return true;
      }
    }
  }
  return false;
}

/**
 * The Recycle Bin settings Windows keeps for a volume (Explorer's per-drive "Custom size" and
 * "Don't move files to the Recycle Bin"), or nothing when they can't be read.
 */
std::optional<RecycleBinLimits> ReadRecycleBinLimits(const std::wstring& volume) {
  const size_t open = volume.find(L'{'), close = volume.find(L'}');
  if (open == std::wstring::npos || close == std::wstring::npos || close < open) return std::nullopt;
  const std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\BitBucket\\Volume\\" +
                           volume.substr(open, close - open + 1);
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
  result.outcome = RecycleOutcome::kNotRecyclable;
  // Decided here, before anything is touched: told to recycle a file bigger than the bin allows,
  // the shell deletes it for good without a word (tested on Dan's PC with a 4 TB sparse dummy;
  // a progress sink's PreDeleteItem didn't see it coming). Anything unsure counts as "won't fit".
  const std::optional<std::wstring> volume = RealVolume(path);
  // Only fixed local drives have a Recycle Bin; a USB stick or network share deletes outright.
  if (!volume || GetDriveTypeW(volume->c_str()) != DRIVE_FIXED || RecycleBinPolicySet()) return result;
  std::error_code ec;
  const uint64_t file_size = fs::file_size(path, ec);
  if (ec || !FitsRecycleBin(file_size, ReadRecycleBinLimits(*volume))) return result;
  result.outcome = RecycleOutcome::kFailed;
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
