// eatlead launcher - the Windows half of the disc icon against the real shell link object and a
// real window: built with MinGW and run under Wine by shortcut_icon_wine_test.sh (or on Windows).
// Usage: shortcut_icon_wine_test <png file>. Exit code = failures. The PNG is made up by the script.

#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "core/shortcut_icon.h"
#include "core/window_icon.h"

using namespace eatlead::launcher;
namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) ++g_failures;
}

bool MakeShortcut(const fs::path& lnk, const fs::path& target) {
  IShellLinkW* link = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                              reinterpret_cast<void**>(&link)))) {
    return false;
  }
  IPersistFile* file = nullptr;
  bool ok = SUCCEEDED(link->SetPath(target.c_str())) &&
            SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))) &&
            SUCCEEDED(file->Save(lnk.c_str(), TRUE));
  if (file) file->Release();
  link->Release();
  return ok;
}

/** The shortcut's icon location as a fresh load reads it. */
ShortcutState Read(const fs::path& lnk) {
  ShortcutState state;
  IShellLinkW* link = nullptr;
  IPersistFile* file = nullptr;
  if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                 reinterpret_cast<void**>(&link))) &&
      SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))) &&
      SUCCEEDED(file->Load(lnk.c_str(), STGM_READ))) {
    wchar_t buffer[MAX_PATH] = {};
    if (link->GetPath(buffer, MAX_PATH, nullptr, SLGP_RAWPATH) == S_OK) state.target = buffer;
    buffer[0] = 0;
    if (SUCCEEDED(link->GetIconLocation(buffer, MAX_PATH, &state.icon_index))) state.icon = buffer;
  }
  if (file) file->Release();
  if (link) link->Release();
  return state;
}

std::vector<char> Bytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void Shortcuts(const fs::path& root) {
  const fs::path exe = root / "program" / "eatlead.exe";
  const fs::path other = root / "elsewhere" / "eatlead.exe";
  const fs::path icon = root / "local" / "title.ico";
  for (const fs::path& file : {exe, other, icon}) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "x";
  }
  const fs::path ours = root / "Eat Lead.lnk";
  const fs::path theirs = root / "Other.lnk";
  Check(MakeShortcut(ours, exe) && MakeShortcut(theirs, other), "shortcuts made");
  Check(ShortcutTargetsExe(Read(ours).target, exe), "the shell reads back our target");

  ShortcutResult result = UpdateShortcutIcon(ours, exe, icon, true);
  Check(result.error.empty() && result.change == ShortcutChange::kSetTitleIcon, "on: set to title.ico");
  ShortcutState state = Read(ours);
  Check(state.icon == icon && state.icon_index == 0, "on: saved as title.ico,0");
  Check(ShortcutTargetsExe(state.target, exe), "on: the target is kept");
  result = UpdateShortcutIcon(ours, exe, icon, true);
  Check(result.error.empty() && result.change == ShortcutChange::kLeave, "on again: left alone");

  result = UpdateShortcutIcon(ours, exe, icon, false);
  Check(result.error.empty() && result.change == ShortcutChange::kRestoreExeIcon, "off: restored");
  state = Read(ours);
  Check(state.icon == exe && state.icon_index == 0, "off: saved as eatlead.exe,0");
  result = UpdateShortcutIcon(ours, exe, icon, false);
  Check(result.error.empty() && result.change == ShortcutChange::kLeave, "off again: left alone");
  result = UpdateShortcutIcon(ours, exe, icon, true);
  Check(result.change == ShortcutChange::kSetTitleIcon, "on after off: set again");

  // A shortcut to another copy: the guard leaves the file exactly as it was, either way.
  const std::vector<char> before = Bytes(theirs);
  result = UpdateShortcutIcon(theirs, exe, icon, true);
  Check(result.error.empty() && result.change == ShortcutChange::kLeave, "other exe, on: left alone");
  result = UpdateShortcutIcon(theirs, exe, icon, false);
  Check(result.change == ShortcutChange::kLeave, "other exe, off: left alone");
  Check(Bytes(theirs) == before, "other exe: file unchanged");

  result = UpdateShortcutIcon(root / "missing.lnk", exe, icon, true);
  Check(!result.error.empty() && result.change == ShortcutChange::kLeave, "missing shortcut: an error");
  Check(!CurrentExePath().empty(), "CurrentExePath");
}

void Window(const std::vector<uint8_t>& png) {
  WNDCLASSW cls = {};
  cls.lpfnWndProc = DefWindowProcW;
  cls.hInstance = GetModuleHandleW(nullptr);
  cls.hIcon = LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
  cls.lpszClassName = L"eatlead_icon_test";
  RegisterClassW(&cls);
  // What SetWindowIconFromPng asks of Windows: a PNG read as icon image data.
  const HICON from_png = CreateIconFromResourceEx(const_cast<PBYTE>(png.data()), static_cast<DWORD>(png.size()),
                                                  TRUE, 0x00030000, 32, 32, LR_DEFAULTCOLOR);
  Check(from_png != nullptr, "the PNG reads as an icon");
  if (from_png) DestroyIcon(from_png);
  HWND window = CreateWindowW(cls.lpszClassName, L"test", WS_OVERLAPPEDWINDOW, 0, 0, 200, 200, nullptr,
                              nullptr, cls.hInstance, nullptr);
  if (!window) {
    // Wine without a working display driver (a headless server): the window checks need Windows.
    std::printf("SKIP window checks: no window could be made here (error %lu)\n", GetLastError());
    return;
  }
  auto big = [&] { return SendMessageW(window, WM_GETICON, ICON_BIG, 0); };
  auto small_icon = [&] { return SendMessageW(window, WM_GETICON, ICON_SMALL, 0); };
  Check(big() == 0, "a new window has no icon of its own (the class icon shows)");
  Check(SetWindowIconFromPng(window, png), "PNG icon set");
  const LRESULT set_big = big();
  Check(set_big != 0 && small_icon() != 0, "big and small icons on the window");
  Check(!SetWindowIconFromPng(window, {1, 2, 3, 4}), "not a PNG: refused");
  Check(big() == set_big, "not a PNG: the icons stay as they were");
  ResetWindowIcon(window);
  Check(big() == 0 && small_icon() == 0, "reset: back to the class icon");
  Check(!SetWindowIconFromPng(nullptr, png), "no window: refused");
  DestroyWindow(window);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::printf("usage: shortcut_icon_wine_test <png>\n");
    return 1;
  }
  std::ifstream in(argv[1], std::ios::binary);
  const std::vector<uint8_t> png{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  wchar_t temp[MAX_PATH];
  GetTempPathW(MAX_PATH, temp);
  const fs::path root = fs::path(temp) / L"eatlead_icon_test";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root);
  Shortcuts(root);
  Window(png);
  fs::remove_all(root, ec);
  CoUninitialize();
  std::printf("%d failure(s)\n", g_failures);
  return g_failures;
}
