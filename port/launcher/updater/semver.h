// eatlead updater - version numbers: MAJOR.MINOR.PATCH with an optional -prerelease

#pragma once

#include <compare>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace eatlead::launcher {

struct Version {
  int major = 0;
  int minor = 0;
  int patch = 0;
  std::vector<std::string> prerelease;  ///< "beta.1" -> {"beta", "1"}; empty for a release.

  /** Parses "1.2.3", "v1.2.3", "1.2.3-beta.1". Build metadata (+...) is ignored. */
  static std::optional<Version> Parse(std::string_view text);
  std::string ToString() const;
  bool IsPrerelease() const { return !prerelease.empty(); }

  /** SemVer 2.0 precedence. */
  std::strong_ordering operator<=>(const Version& other) const;
  bool operator==(const Version& other) const { return (*this <=> other) == 0; }
};

/** The version this exe was built as (EATLEAD_VERSION). */
const Version& CurrentVersion();

}  // namespace eatlead::launcher
