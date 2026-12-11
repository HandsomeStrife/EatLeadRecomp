// eatlead launcher - open a web page

#include "open_url.h"

#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#else
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace eatlead::launcher {

bool OpenUrl(const std::string& url) {
  // Only web pages: never hand the shell anything that could run a program.
  if (!url.starts_with("https://")) return false;
#ifdef _WIN32
  const int length = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
  std::wstring wide(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, wide.data(), length);
  const auto result = reinterpret_cast<INT_PTR>(
      ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
  return result > 32;
#else
  char* argv[] = {const_cast<char*>("xdg-open"), const_cast<char*>(url.c_str()), nullptr};
  pid_t pid = 0;
  if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, environ) != 0) return false;
  // xdg-open returns quickly after handing over to the browser.
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

bool OpenFolder(const std::filesystem::path& folder) {
  // A folder only: the shell runs a program it is handed, and opens a document in its app.
  std::error_code ec;
  if (std::filesystem::symlink_status(folder, ec).type() != std::filesystem::file_type::directory) return false;
#ifdef _WIN32
  // Shell extensions may need COM on the calling thread (often a fresh one here).
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  const auto result = reinterpret_cast<INT_PTR>(
      ShellExecuteW(nullptr, L"explore", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
  if (SUCCEEDED(com)) CoUninitialize();
  return result > 32;
#else
  // Not waited for: without a file manager xdg-open may never return, and the caller is a screen's
  // frame loop. A shell starts it in the background and exits at once (the path is its $1, never
  // part of the command), so there is nothing left to reap.
  const std::string path = folder.string();
  char* argv[] = {const_cast<char*>("sh"), const_cast<char*>("-c"),
                  const_cast<char*>("xdg-open \"$1\" </dev/null >/dev/null 2>&1 &"), const_cast<char*>("sh"),
                  const_cast<char*>(path.c_str()), nullptr};
  pid_t pid = 0;
  if (posix_spawnp(&pid, "sh", nullptr, nullptr, argv, environ) != 0) return false;
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

}  // namespace eatlead::launcher
