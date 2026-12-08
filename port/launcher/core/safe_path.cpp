// eatlead launcher - safe relative paths

#include "safe_path.h"

#include <iterator>

namespace eatlead::launcher {

bool IsSafeName(std::string_view name) {
  if (name.empty() || name.size() > 255 || name == "." || name == "..") return false;
  if (name.back() == '.' || name.back() == ' ') return false;
  for (const char c : name) {
    if (static_cast<unsigned char>(c) < 0x20 || std::string_view("/\\:<>\"|?*").find(c) != std::string_view::npos) {
      return false;
    }
  }
  // Windows device names, also with an extension ("nul.txt") or trailing spaces before it.
  std::string_view stem = name.substr(0, name.find('.'));
  while (!stem.empty() && stem.back() == ' ') stem.remove_suffix(1);
  for (std::string_view device : {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"}) {
    if (EqualsNoCase(stem, device)) return false;
  }
  if (stem.size() == 4 && (EqualsNoCase(stem.substr(0, 3), "COM") || EqualsNoCase(stem.substr(0, 3), "LPT")) &&
      stem[3] >= '0' && stem[3] <= '9') {
    return false;
  }
  return true;
}

bool IsReadableName(std::string_view name) {
  if (name.empty() || name == "." || name == "..") return false;
  for (const char c : name) {
    if (c == '/' || c == '\\' || static_cast<unsigned char>(c) < 0x20) return false;
  }
  return true;
}

bool AcceptMissedClick(bool hovered_now, bool hovered_previous_frame, bool destructive) {
  return hovered_now && (!destructive || hovered_previous_frame);
}

bool IsSafeRelativePath(std::string_view path) {
  if (path.empty() || path.size() > 1024) return false;
  while (!path.empty()) {
    const size_t slash = path.find('/');
    if (!IsSafeName(path.substr(0, slash))) return false;
    if (slash == std::string_view::npos) break;
    path.remove_prefix(slash + 1);
    if (path.empty()) return false;  // A trailing slash.
  }
  return true;
}

std::optional<fs::path> ContainedPath(const fs::path& root, std::string_view path) {
  if (!IsSafeRelativePath(path)) return std::nullopt;
  const fs::path relative = PathFromUtf8(path);
  if (relative.has_root_name() || relative.has_root_directory()) return std::nullopt;
  const fs::path base = root.lexically_normal();
  const fs::path joined = (root / relative).lexically_normal();
  // Every component of the base must lead the joined path.
  auto b = base.begin(), j = joined.begin();
  for (; b != base.end(); ++b, ++j) {
    if (b->empty() && std::next(b) == base.end()) break;  // "dir/" ends in an empty element.
    if (j == joined.end() || *b != *j) return std::nullopt;
  }
  return joined;
}

}  // namespace eatlead::launcher
