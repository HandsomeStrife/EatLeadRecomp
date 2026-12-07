// eatlead launcher - finding the disc image

#include "game_finder.h"

#include <algorithm>
#include <cstdlib>

#include "probe.h"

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
#endif

bool IsHiddenName(const fs::path& path) {
  const std::string name = PathToUtf8(path.filename());
  return name.starts_with('.') || name.starts_with('$') || EqualsNoCase(name, "node_modules") ||
         EqualsNoCase(name, "AppData");
}

}  // namespace

std::vector<fs::path> DefaultSearchFolders() {
  std::vector<fs::path> folders;
#ifdef _WIN32
  for (REFKNOWNFOLDERID id : {FOLDERID_Downloads, FOLDERID_Desktop, FOLDERID_Documents}) {
    if (fs::path folder = KnownFolder(id); !folder.empty()) folders.push_back(folder);
  }
#else
  const char* home = std::getenv("HOME");
  if (home) {
    for (const char* name : {"Downloads", "Desktop", "Documents"}) folders.push_back(fs::path(home) / name);
  }
#endif
  std::vector<fs::path> unique;
  for (const fs::path& folder : folders) {
    if (std::ranges::find(unique, folder) == unique.end()) unique.push_back(folder);
  }
  return unique;
}

std::vector<fs::path> FindDiscImages(const std::vector<fs::path>& folders, int depth, uint64_t min_size,
                                     size_t max_files) {
  struct Found {
    fs::path path;
    fs::file_time_type time;
  };
  std::vector<Found> found;
  size_t seen = 0;
  std::error_code ec;
  for (const fs::path& root : folders) {
    if (!fs::is_directory(root, ec)) continue;
    std::vector<std::pair<fs::path, int>> pending = {{root, 0}};
    while (!pending.empty() && seen < max_files) {
      auto [dir, level] = std::move(pending.back());
      pending.pop_back();
      for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
           !ec && it != fs::directory_iterator() && seen < max_files; it.increment(ec)) {
        ++seen;
        const fs::path& path = it->path();
        if (it->is_symlink(ec)) continue;
        if (it->is_directory(ec)) {
          if (level < depth && !IsHiddenName(path)) pending.emplace_back(path, level + 1);
          continue;
        }
        if (!EqualsNoCase(PathToUtf8(path.extension()), ".iso")) continue;
        if (it->file_size(ec) < min_size || ec) continue;
        found.push_back({path, it->last_write_time(ec)});
      }
      ec.clear();
    }
  }
  std::ranges::sort(found, [](const Found& a, const Found& b) { return a.time > b.time; });
  std::vector<fs::path> paths;
  for (Found& item : found) paths.push_back(std::move(item.path));
  return paths;
}

std::optional<fs::path> FindGame(const std::vector<fs::path>& candidates, const DiscManifest& manifest,
                                 const std::atomic<bool>* cancel) {
  for (const fs::path& candidate : candidates) {
    if (cancel && cancel->load()) return std::nullopt;
    if (ProbeSource(candidate, manifest).Ok()) return candidate;
  }
  return std::nullopt;
}

}  // namespace eatlead::launcher
