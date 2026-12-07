// eatlead launcher - paths

#include "paths.h"

#include <cstdlib>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#endif

namespace eatlead::launcher {

namespace {

#ifdef _WIN32
fs::path KnownFolder(REFKNOWNFOLDERID id) {
  PWSTR raw = nullptr;
  fs::path result;
  if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw))) result = raw;
  CoTaskMemFree(raw);
  return result;
}
#else
fs::path XdgFolder(const char* variable, const char* fallback) {
  if (const char* value = std::getenv(variable); value && *value == '/') return value;
  const char* home = std::getenv("HOME");
  return fs::path(home ? home : "/tmp") / fallback;
}
#endif

}  // namespace

bool CanWriteTo(const fs::path& dir) {
  std::error_code ec;
  fs::path probe_dir = dir;
  while (!probe_dir.empty() && !fs::exists(probe_dir, ec)) {
    if (probe_dir == probe_dir.parent_path()) break;
    probe_dir = probe_dir.parent_path();
  }
  if (probe_dir.empty()) return false;
  const fs::path probe = probe_dir / ".eatlead-write-test";
  FileWriter writer;
  if (!writer.Create(probe)) return false;
  writer.Close();
  fs::remove(probe, ec);
  return true;
}

fs::path LauncherPaths::DefaultGameDir() const {
  if (CanWriteTo(exe_dir)) return exe_dir / "game";
  return local_root / "game";
}

LauncherPaths ResolvePaths(const fs::path& exe_dir) {
  LauncherPaths paths;
  paths.exe_dir = exe_dir;
  std::error_code ec;
  if (fs::exists(exe_dir / kPortableMarker, ec)) {
    paths.portable = true;
    paths.config_root = exe_dir;
    paths.local_root = exe_dir;
    return paths;
  }
#ifdef _WIN32
  paths.config_root = KnownFolder(FOLDERID_RoamingAppData) / kAppFolderName;
  paths.local_root = KnownFolder(FOLDERID_LocalAppData) / kAppFolderName;
#else
  paths.config_root = XdgFolder("XDG_CONFIG_HOME", ".config") / kAppFolderName;
  paths.local_root = XdgFolder("XDG_CACHE_HOME", ".cache") / kAppFolderName;
#endif
  return paths;
}

}  // namespace eatlead::launcher
