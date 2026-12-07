// eatlead updater - versions

#include "semver.h"

#include <charconv>
#include <cstdlib>

namespace eatlead::launcher {

namespace {

bool ParseInt(std::string_view text, int& out) {
  if (text.empty() || (text.size() > 1 && text[0] == '0')) return false;
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
  return ec == std::errc() && end == text.data() + text.size() && out >= 0;
}

bool IsNumeric(std::string_view text) {
  if (text.empty()) return false;
  for (char c : text) {
    if (c < '0' || c > '9') return false;
  }
  return true;
}

}  // namespace

std::optional<Version> Version::Parse(std::string_view text) {
  if (text.starts_with('v')) text.remove_prefix(1);
  if (const size_t plus = text.find('+'); plus != std::string_view::npos) text = text.substr(0, plus);
  std::string_view pre;
  if (const size_t dash = text.find('-'); dash != std::string_view::npos) {
    pre = text.substr(dash + 1);
    text = text.substr(0, dash);
    if (pre.empty()) return std::nullopt;
  }
  Version version;
  int* parts[] = {&version.major, &version.minor, &version.patch};
  for (int i = 0; i < 3; ++i) {
    const size_t dot = text.find('.');
    if ((i < 2) == (dot == std::string_view::npos)) return std::nullopt;
    if (!ParseInt(text.substr(0, dot), *parts[i])) return std::nullopt;
    text.remove_prefix(dot == std::string_view::npos ? text.size() : dot + 1);
  }
  while (!pre.empty()) {
    const size_t dot = pre.find('.');
    const std::string_view id = pre.substr(0, dot);
    if (id.empty()) return std::nullopt;
    for (char c : id) {
      const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                      (c >= 'A' && c <= 'Z') || c == '-';
      if (!ok) return std::nullopt;
    }
    version.prerelease.emplace_back(id);
    if (dot == std::string_view::npos) break;
    pre.remove_prefix(dot + 1);
    if (pre.empty()) return std::nullopt;
  }
  return version;
}

std::string Version::ToString() const {
  std::string text = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
  for (size_t i = 0; i < prerelease.size(); ++i) text += (i == 0 ? "-" : ".") + prerelease[i];
  return text;
}

std::strong_ordering Version::operator<=>(const Version& other) const {
  if (auto c = major <=> other.major; c != 0) return c;
  if (auto c = minor <=> other.minor; c != 0) return c;
  if (auto c = patch <=> other.patch; c != 0) return c;
  // A release ranks above any prerelease of the same version.
  if (prerelease.empty() || other.prerelease.empty()) {
    return prerelease.empty() <=> other.prerelease.empty();
  }
  for (size_t i = 0; i < prerelease.size() && i < other.prerelease.size(); ++i) {
    const std::string& a = prerelease[i];
    const std::string& b = other.prerelease[i];
    const bool an = IsNumeric(a), bn = IsNumeric(b);
    if (an && bn) {
      if (a.size() != b.size()) return a.size() <=> b.size();
      if (auto c = a <=> b; c != 0) return c;
    } else if (an != bn) {
      return an ? std::strong_ordering::less : std::strong_ordering::greater;
    } else if (auto c = a <=> b; c != 0) {
      return c;
    }
  }
  return prerelease.size() <=> other.prerelease.size();
}

// Lets the release script read which version an exe was built as (eatlead-disc-tool exe-version).
extern "C" const char eatlead_version_marker[] = "EATLEAD_VERSION=" EATLEAD_VERSION;

const Version& CurrentVersion() {
  static const Version version = [] {
    // Keeps the marker in the binary whatever the linker's dead-data removal does.
    (void)*static_cast<const volatile char*>(eatlead_version_marker);
    auto parsed = Version::Parse(EATLEAD_VERSION);
    return parsed ? *parsed : Version{};
  }();
  return version;
}

}  // namespace eatlead::launcher
