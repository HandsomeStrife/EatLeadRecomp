// eatlead launcher - paths

#include "paths.h"

#include <cstdlib>
#include <string_view>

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

namespace {
/**
 * Windows drops a trailing space or dot from a path's last name when it looks a folder up, but not
 * when it makes a file inside it: "D:\Data " finds D:\Data, and then nothing can be written. No
 * folder can have such a name there, so it isn't one.
 */
bool NotAFolderName(const fs::path& path) {
#ifdef _WIN32
  const std::wstring name = path.filename().wstring();
  return !name.empty() && name != L"." && name != L".." && (name.back() == L' ' || name.back() == L'.');
#else
  (void)path;
  return false;
#endif
}
}  // namespace

fs::path LauncherPaths::DefaultGameDir() const {
  // The launcher asks for one data folder for everything a game writes: the copy goes there too.
  if (launcher_data) return config_root / "game";
  if (CanWriteTo(exe_dir)) return exe_dir / "game";
  return local_root / "game";
}

RecompLauncherEnv RecompLauncherEnv::FromProcess() {
  RecompLauncherEnv env;
#ifdef _WIN32
  // Wide, so a data folder under a non-ASCII user name survives.
  const auto read = [](const wchar_t* name) -> std::optional<std::wstring> {
    // The size with the terminating null: 1 for a variable set but empty, 0 when it isn't set.
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (size == 0) return std::nullopt;
    std::wstring value(size, L'\0');
    const DWORD got = GetEnvironmentVariableW(name, value.data(), size);
    value.resize(got < size ? got : 0);
    return value;
  };
  if (const auto value = read(L"RECOMPLAUNCHER")) env.present = !value->empty() && *value != L"0";
  if (const auto value = read(L"RECOMPLAUNCHER_DATA")) env.data = fs::path(*value);
#else
  if (const char* value = std::getenv("RECOMPLAUNCHER")) env.present = *value && std::string_view(value) != "0";
  if (const char* value = std::getenv("RECOMPLAUNCHER_DATA")) env.data = fs::path(value);
#endif
  return env;
}

LauncherPaths ResolvePaths(const fs::path& exe_dir) { return ResolvePaths(exe_dir, RecompLauncherEnv::FromProcess()); }

LauncherPaths ResolvePaths(const fs::path& exe_dir, const RecompLauncherEnv& launcher) {
  LauncherPaths paths;
  paths.exe_dir = exe_dir;
  // A data folder is the launcher's word as much as RECOMPLAUNCHER is: the real launcher always sets
  // both, and our updater and shortcut edits next to its data folder would fight it.
  const bool has_data = launcher.data && !launcher.data->empty();
  paths.recomp_launcher = launcher.present || has_data;
  std::error_code ec;
  if (launcher.data && launcher.data->empty()) {
    paths.data_note = "RECOMPLAUNCHER_DATA is empty; using the usual folders";
  } else if (launcher.data) {
    fs::path data = launcher.data->lexically_normal();
    if (!data.has_filename() && data.has_relative_path()) data = data.parent_path();  // A trailing separator
    const std::string shown = PathToUtf8(*launcher.data);
    // Never created here: the launcher makes it before the game starts, so a missing one means a
    // moved or unplugged folder, and a fresh empty one would hide the player's saves.
    if (!data.is_absolute()) {
      paths.data_error = "RECOMPLAUNCHER_DATA is not a full path: " + shown;
    } else if (NotAFolderName(data) || (fs::exists(data, ec) && !fs::is_directory(data, ec))) {
      paths.data_error = "RECOMPLAUNCHER_DATA isn't a folder: " + shown;
    } else if (!fs::is_directory(data, ec)) {
      paths.data_error = "RECOMPLAUNCHER_DATA names a folder that doesn't exist: " + shown;
    } else if (!CanWriteTo(data)) {
      paths.data_error = "RECOMPLAUNCHER_DATA names a folder the game can't write to: " + shown;
    } else {
      paths.launcher_data = true;
      paths.config_root = data;
      paths.local_root = data;
      paths.data_note = launcher.present ? "Recomp Launcher's data folder holds settings, saves, caches and logs"
                                         : "Recomp Launcher's data folder holds settings, saves, caches and logs "
                                           "(RECOMPLAUNCHER isn't set, but the data folder means the launcher)";
    }
    return paths;
  }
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
