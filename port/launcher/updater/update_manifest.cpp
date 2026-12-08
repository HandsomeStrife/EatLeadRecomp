// eatlead updater - update.toml

#include "update_manifest.h"

#include <format>
#include <sstream>

#include "core/file_io.h"
#include "core/safe_path.h"

#define TOML_EXCEPTIONS 0
#include "toml.hpp"

namespace eatlead::launcher {

namespace {

constexpr int kSchema = 1;
constexpr uint64_t kMaxFileSize = 1ull << 30;
constexpr size_t kMaxFiles = 4096;

// Never written by an update: game data, the player's files, and the updater's own state.
constexpr std::string_view kProtected[] = {
    "game/", "user/", "mods/", "cache/", "logs/", "updates/", ".update/",
};
constexpr std::string_view kProtectedFiles[] = {
    "portable.txt", "eatlead.toml", "install.toml",
};

}  // namespace

bool IsAllowedUpdatePath(std::string_view path) {
  if (path.empty() || path.size() > 260) return false;
  if (path.front() == '/' || path.back() == '/') return false;
  if (path.find('\\') != std::string_view::npos || path.find(':') != std::string_view::npos) {
    return false;
  }
  // Every component must be a plain name, portable to Windows (no device names such as "nul",
  // no trailing dots), and not an 8.3 short name ("GAME~1"), which could alias a protected folder.
  std::string_view rest = path;
  while (!rest.empty()) {
    const size_t slash = rest.find('/');
    const std::string_view part = rest.substr(0, slash);
    if (!IsSafeName(part)) return false;
    for (size_t i = 0; i + 1 < part.size(); ++i) {
      if (part[i] == '~' && part[i + 1] >= '0' && part[i + 1] <= '9') return false;
    }
    rest.remove_prefix(slash == std::string_view::npos ? rest.size() : slash + 1);
  }
  const std::string lower = ToLowerAscii(path);
  for (std::string_view prefix : kProtected) {
    if (lower.starts_with(prefix) || lower + "/" == prefix) return false;
  }
  for (std::string_view file : kProtectedFiles) {
    if (lower == file) return false;
  }
  return true;
}

std::expected<UpdateManifest, std::string> UpdateManifest::Parse(std::string_view text) {
  toml::parse_result parsed = toml::parse(text);
  if (!parsed) {
    return std::unexpected(std::format("update.toml: {}", parsed.error().description()));
  }
  const toml::table& root = parsed.table();
  const auto fail = [](std::string_view why) {
    return std::unexpected(std::format("update.toml: {}", why));
  };
  const auto update = root["update"];
  if (update["schema"].value_or(0) != kSchema) return fail("unknown schema");
  UpdateManifest manifest;
  const auto version = Version::Parse(update["version"].value_or(std::string()));
  const auto min_from = Version::Parse(update["min_from"].value_or(std::string("0.0.0")));
  if (!version || !min_from) return fail("bad version");
  manifest.version = *version;
  manifest.min_from = *min_from;
  manifest.channel = update["channel"].value_or(std::string("stable"));
  if (manifest.channel != "stable" && manifest.channel != "beta") return fail("bad channel");
  manifest.released = update["released"].value_or(std::string());
  manifest.notes = update["notes"].value_or(std::string());

  const auto package = root["package"];
  manifest.package_url = package["url"].value_or(std::string());
  manifest.package_size = static_cast<uint64_t>(package["size"].value_or(int64_t{0}));
  const auto package_hash = Sha256FromHex(package["sha256"].value_or(std::string()));
  if (manifest.package_url.empty() || !package_hash || manifest.package_size == 0 ||
      manifest.package_size > kMaxFileSize) {
    return fail("bad package");
  }
  manifest.package_sha256 = *package_hash;
  const std::string& url = manifest.package_url;
  const bool bare_name = url.find('/') == std::string::npos && url.find('\\') == std::string::npos &&
                         url.find(':') == std::string::npos && url != "." && url != "..";
  if (!bare_name && !url.starts_with("https://github.com/")) {
    return fail("the package must be next to update.toml or on github.com");
  }

  if (const toml::array* files = root["file"].as_array()) {
    for (const toml::node& node : *files) {
      const toml::table* entry = node.as_table();
      if (!entry) return fail("bad file entry");
      UpdateFile file;
      file.path = (*entry)["path"].value_or(std::string());
      file.size = static_cast<uint64_t>((*entry)["size"].value_or(int64_t{-1}));
      const auto hash = Sha256FromHex((*entry)["sha256"].value_or(std::string()));
      if (!IsAllowedUpdatePath(file.path)) return fail(std::format("path not allowed: '{}'", file.path));
      if (!hash || file.size > kMaxFileSize) return fail(std::format("bad entry for '{}'", file.path));
      file.sha256 = *hash;
      for (const UpdateFile& other : manifest.files) {
        if (EqualsNoCase(other.path, file.path)) return fail(std::format("'{}' listed twice", file.path));
      }
      manifest.files.push_back(std::move(file));
      if (manifest.files.size() > kMaxFiles) return fail("too many files");
    }
  }
  if (manifest.files.empty()) return fail("no files");
  if (const toml::array* remove = root["remove"]["paths"].as_array()) {
    for (const toml::node& node : *remove) {
      const auto path = node.value<std::string>();
      if (!path || !IsAllowedUpdatePath(*path)) return fail("remove path not allowed");
      manifest.remove.push_back(*path);
    }
  }
  return manifest;
}

std::string UpdateManifest::Serialize() const {
  toml::table update{{"schema", kSchema},          {"version", version.ToString()},
                     {"channel", channel},          {"released", released},
                     {"min_from", min_from.ToString()}, {"notes", notes}};
  toml::table package{{"url", package_url},
                      {"size", static_cast<int64_t>(package_size)},
                      {"sha256", ToHex(package_sha256)}};
  toml::array file_list;
  for (const UpdateFile& file : files) {
    file_list.push_back(toml::table{{"path", file.path},
                                    {"size", static_cast<int64_t>(file.size)},
                                    {"sha256", ToHex(file.sha256)}});
  }
  toml::array remove_list;
  for (const std::string& path : remove) remove_list.push_back(path);
  toml::table root{{"update", update}, {"package", package}, {"file", file_list},
                   {"remove", toml::table{{"paths", remove_list}}}};
  std::ostringstream out;
  out << root << "\n";
  return out.str();
}

}  // namespace eatlead::launcher
