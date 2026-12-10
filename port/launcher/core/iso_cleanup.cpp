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
 * Watches a delete for the moment the shell decides an item can't go to the Recycle Bin (too big
 * for it, or a drive without one): it then calls PreDeleteItem without TSF_DELETE_RECYCLE_IF_POSSIBLE,
 * and this cancels, so the file is never deleted for good without the player saying so.
 */
class RecycleOnlySink final : public IFileOperationProgressSink {
 public:
  bool would_destroy = false;

  // IUnknown, on the stack for one operation.
  IFACEMETHODIMP QueryInterface(REFIID riid, void** out) override {
    if (riid == IID_IUnknown || riid == IID_IFileOperationProgressSink) {
      *out = static_cast<IFileOperationProgressSink*>(this);
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  IFACEMETHODIMP_(ULONG) AddRef() override { return 2; }
  IFACEMETHODIMP_(ULONG) Release() override { return 1; }

  IFACEMETHODIMP PreDeleteItem(DWORD flags, IShellItem*) override {
    if (!(flags & TSF_DELETE_RECYCLE_IF_POSSIBLE)) {
      would_destroy = true;
      return HRESULT_FROM_WIN32(ERROR_CANCELLED);
    }
    return S_OK;
  }

  IFACEMETHODIMP StartOperations() override { return S_OK; }
  IFACEMETHODIMP FinishOperations(HRESULT) override { return S_OK; }
  IFACEMETHODIMP PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
  IFACEMETHODIMP PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
  IFACEMETHODIMP PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
  IFACEMETHODIMP PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override {
    return S_OK;
  }
  IFACEMETHODIMP PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
  IFACEMETHODIMP PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override {
    return S_OK;
  }
  IFACEMETHODIMP PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem*) override { return S_OK; }
  IFACEMETHODIMP PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
  IFACEMETHODIMP PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override {
    return S_OK;
  }
  IFACEMETHODIMP UpdateProgress(UINT, UINT) override { return S_OK; }
  IFACEMETHODIMP ResetTimer() override { return S_OK; }
  IFACEMETHODIMP PauseTimer() override { return S_OK; }
  IFACEMETHODIMP ResumeTimer() override { return S_OK; }
};

RecycleResult RecycleWithShell(const fs::path& path) {
  RecycleResult result;
  // Only fixed local drives have a Recycle Bin; a USB stick or network share deletes outright.
  const std::wstring root = path.root_path().wstring();
  if (root.size() < 3 || GetDriveTypeW(root.c_str()) != DRIVE_FIXED) {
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
    hr = operation->SetOperationFlags(FOF_ALLOWUNDO | FOFX_RECYCLEONDELETE | FOF_NOCONFIRMATION |
                                      FOF_SILENT | FOF_NOERRORUI);
  }
  if (SUCCEEDED(hr)) hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item));
  RecycleOnlySink sink;
  DWORD cookie = 0;
  if (SUCCEEDED(hr)) hr = operation->Advise(&sink, &cookie);
  if (SUCCEEDED(hr)) hr = operation->DeleteItem(item, nullptr);
  if (SUCCEEDED(hr)) hr = operation->PerformOperations();
  BOOL aborted = FALSE;
  if (operation) operation->GetAnyOperationsAborted(&aborted);
  if (cookie) operation->Unadvise(cookie);
  if (item) item->Release();
  if (operation) operation->Release();
  CoUninitialize();
  std::error_code ec;
  if (sink.would_destroy) {
    result.outcome = fs::exists(path, ec) ? RecycleOutcome::kNotRecyclable : RecycleOutcome::kFailed;
    if (result.outcome == RecycleOutcome::kFailed) result.error = "the file went, but not to the Recycle Bin";
  } else if (SUCCEEDED(hr) && !aborted && !fs::exists(path, ec)) {
    result.outcome = RecycleOutcome::kRecycled;
  } else {
    result.error = std::format("Windows said {:#010x}", static_cast<uint32_t>(hr));
  }
  return result;
}

}  // namespace
#endif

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
