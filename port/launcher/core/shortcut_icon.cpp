// eatlead launcher - the installer's shortcuts and the disc icon. See shortcut_icon.h.

#include "shortcut_icon.h"

#include <algorithm>
#include <cstdio>

#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#endif

namespace eatlead::launcher {

namespace fs = std::filesystem;

namespace {

using Native = fs::path::string_type;

/**
 * A path as Windows compares it: either slash, "." and ".." resolved, no trailing slash, no "\\?\"
 * prefix, ASCII case folded. Letters outside ASCII keep their case, so a name that differs only
 * there doesn't match and its shortcut is left alone.
 */
Native Comparable(const fs::path& path) {
  using Char = Native::value_type;
  const auto slashes = [](Native& text) { std::replace(text.begin(), text.end(), Char('\\'), Char('/')); };
  Native text = path.native();
  slashes(text);
  const Native long_prefix = {Char('/'), Char('/'), Char('?'), Char('/')};
  if (text.compare(0, long_prefix.size(), long_prefix) == 0) text.erase(0, long_prefix.size());
  text = fs::path(text).lexically_normal().native();
  slashes(text);  // Windows' lexically_normal turns them back into backslashes.
  while (text.size() > 1 && text.back() == Char('/')) text.pop_back();
  for (Char& c : text) {
    if (c >= Char('A') && c <= Char('Z')) c = static_cast<Char>(c - Char('A') + Char('a'));
  }
  return text;
}

bool SamePath(const fs::path& a, const fs::path& b) {
  return !a.empty() && !b.empty() && Comparable(a) == Comparable(b);
}

}  // namespace

bool ShortcutTargetsExe(const fs::path& target, const fs::path& exe) {
  return SamePath(target, exe);
}

ShortcutChange DecideShortcutChange(const ShortcutState& shortcut, const fs::path& exe,
                                    const fs::path& title_icon, bool use_title_icon) {
  if (title_icon.empty() || !ShortcutTargetsExe(shortcut.target, exe)) return ShortcutChange::kLeave;
  const bool on_title_icon = SamePath(shortcut.icon, title_icon);
  if (!use_title_icon) return on_title_icon ? ShortcutChange::kRestoreExeIcon : ShortcutChange::kLeave;
  if (on_title_icon && shortcut.icon_index == 0) return ShortcutChange::kLeave;
  // The installer leaves the icon empty (the target's); "off" puts back eatlead.exe,0. Any other
  // icon is one the player chose.
  const bool exe_icon = shortcut.icon.empty() || (SamePath(shortcut.icon, exe) && shortcut.icon_index == 0);
  return exe_icon || on_title_icon ? ShortcutChange::kSetTitleIcon : ShortcutChange::kLeave;
}

#ifdef _WIN32

namespace {

template <class T>
class ComRef {
 public:
  ComRef() = default;
  ~ComRef() {
    if (p_) p_->Release();
  }
  ComRef(const ComRef&) = delete;
  ComRef& operator=(const ComRef&) = delete;
  T** Put() { return &p_; }
  T* operator->() const { return p_; }

 private:
  T* p_ = nullptr;
};

std::string Failed(const char* what, HRESULT hr) {
  char text[96];
  std::snprintf(text, sizeof(text), "%s failed (0x%08lX)", what, static_cast<unsigned long>(hr));
  return text;
}

/** A shortcut's path as stored, with any %VARIABLE% expanded. */
fs::path Expanded(const wchar_t* raw) {
  if (!raw[0]) return {};
  std::wstring out(32768, L'\0');
  const DWORD size = ExpandEnvironmentStringsW(raw, out.data(), static_cast<DWORD>(out.size()));
  if (size == 0 || size > out.size()) return fs::path(raw);
  out.resize(size - 1);
  return fs::path(out);
}

fs::path KnownFolder(REFKNOWNFOLDERID id) {
  PWSTR folder = nullptr;
  fs::path path;
  if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &folder))) path = folder;
  CoTaskMemFree(folder);
  return path;
}

}  // namespace

fs::path CurrentExePath() {
  std::wstring path(32768, L'\0');
  const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
  if (size == 0 || size >= path.size()) return {};
  path.resize(size);
  return fs::path(path);
}

std::vector<fs::path> InstallerShortcuts() {
  // {autoprograms} and {autodesktop} of a per-user install (PrivilegesRequired=lowest).
  std::vector<fs::path> found;
  for (const KNOWNFOLDERID* id : {&FOLDERID_Programs, &FOLDERID_Desktop}) {
    const fs::path folder = KnownFolder(*id);
    if (folder.empty()) continue;
    std::error_code ec;
    const fs::path shortcut = folder / kShortcutFileName;
    if (fs::is_regular_file(shortcut, ec)) found.push_back(shortcut);
  }
  return found;
}

ShortcutResult UpdateShortcutIcon(const fs::path& shortcut, const fs::path& exe, const fs::path& title_icon,
                                  bool use_title_icon) {
  ShortcutResult result;
  // RPC_E_CHANGED_MODE: the thread already has COM, which the shell link works with too.
  const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  struct Uninit {
    bool on;
    ~Uninit() {
      if (on) CoUninitialize();
    }
  } uninit{SUCCEEDED(init)};

  ComRef<IShellLinkW> link;
  HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void**>(link.Put()));
  if (FAILED(hr)) return {ShortcutChange::kLeave, Failed("CoCreateInstance(ShellLink)", hr)};
  ComRef<IPersistFile> file;
  hr = link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(file.Put()));
  if (FAILED(hr)) return {ShortcutChange::kLeave, Failed("IPersistFile", hr)};
  hr = file->Load(shortcut.c_str(), STGM_READ);
  if (FAILED(hr)) return {ShortcutChange::kLeave, Failed("loading the shortcut", hr)};

  std::wstring buffer(32768, L'\0');
  ShortcutState state;
  // S_FALSE: no file system target (a shortcut to something else), which is never ours.
  hr = link->GetPath(buffer.data(), static_cast<int>(buffer.size()), nullptr, SLGP_RAWPATH);
  if (hr == S_OK) state.target = Expanded(buffer.c_str());
  buffer.assign(buffer.size(), L'\0');
  if (SUCCEEDED(link->GetIconLocation(buffer.data(), static_cast<int>(buffer.size()), &state.icon_index))) {
    state.icon = Expanded(buffer.c_str());
  }

  const ShortcutChange change = DecideShortcutChange(state, exe, title_icon, use_title_icon);
  if (change == ShortcutChange::kLeave) return result;
  const fs::path& icon = change == ShortcutChange::kSetTitleIcon ? title_icon : exe;
  hr = link->SetIconLocation(icon.c_str(), 0);
  if (FAILED(hr)) return {ShortcutChange::kLeave, Failed("SetIconLocation", hr)};
  hr = file->Save(shortcut.c_str(), TRUE);
  if (FAILED(hr)) return {ShortcutChange::kLeave, Failed("saving the shortcut", hr)};
  // Explorer redraws the shortcut with its new icon.
  SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, shortcut.c_str(), nullptr);
  result.change = change;
  return result;
}

#else

fs::path CurrentExePath() {
  return {};
}

std::vector<fs::path> InstallerShortcuts() {
  return {};
}

ShortcutResult UpdateShortcutIcon(const fs::path&, const fs::path&, const fs::path&, bool) {
  return {ShortcutChange::kLeave, "shortcuts are Windows only"};
}

#endif

}  // namespace eatlead::launcher
