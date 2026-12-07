// eatlead launcher - install record and startup check

#include "install_state.h"

#include <chrono>
#include <format>
#include <sstream>

#include "game_source.h"
#include "install_job.h"

#define TOML_EXCEPTIONS 0
#include "toml.hpp"

namespace eatlead::launcher {

namespace {

constexpr int kRecordVersion = 1;

toml::array ToArray(const std::vector<std::string>& values) {
  toml::array array;
  for (const std::string& value : values) array.push_back(value);
  return array;
}

std::vector<std::string> FromArray(const toml::node_view<const toml::node>& node) {
  std::vector<std::string> values;
  if (const toml::array* array = node.as_array()) {
    for (const toml::node& item : *array) {
      if (auto text = item.value<std::string>()) values.push_back(*text);
    }
  }
  return values;
}

/** Hashes the entry executable of a source and compares it with the manifest. */
bool EntryMatches(GameSource& source, const DiscManifest& manifest, std::string* detail) {
  const ManifestFile* expected = manifest.EntryFile();
  const SourceFile* entry = source.Find(manifest.Entry());
  if (!entry || !expected) {
    *detail = std::format("{} is missing.", manifest.Entry());
    return false;
  }
  if (entry->size != expected->size) {
    *detail = std::format("{} has the wrong size.", manifest.Entry());
    return false;
  }
  std::vector<uint8_t> buffer(static_cast<size_t>(entry->size));
  if (!source.Read(*entry, 0, buffer.data(), buffer.size())) {
    *detail = std::format("{} can't be read.", manifest.Entry());
    return false;
  }
  if (!expected->Accepts(HashXxh3(buffer))) {
    *detail = std::format("{} has changed.", manifest.Entry());
    return false;
  }
  return true;
}

}  // namespace

std::string_view InstallKindName(InstallKind kind) {
  switch (kind) {
    case InstallKind::kCopy: return "copy";
    case InstallKind::kFolder: return "folder";
    case InstallKind::kImage: return "image";
  }
  return "copy";
}

std::optional<InstallKind> InstallKindFromName(std::string_view name) {
  if (name == "copy") return InstallKind::kCopy;
  if (name == "folder") return InstallKind::kFolder;
  if (name == "image") return InstallKind::kImage;
  return std::nullopt;
}

std::string NowUtc() {
  const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
  return std::format("{:%Y-%m-%dT%H:%M:%SZ}", now);
}

int64_t FileStamp(const fs::path& path) {
  std::error_code ec;
  const auto time = fs::last_write_time(path, ec);
  return ec ? 0 : static_cast<int64_t>(time.time_since_epoch().count());
}

std::expected<InstallRecord, std::string> InstallRecord::Load(const fs::path& file) {
  auto text = ReadTextFile(file, 4 << 20);
  if (!text) return std::unexpected(text.error());
  toml::parse_result parsed = toml::parse(*text);
  if (!parsed) {
    return std::unexpected(std::format("{} is damaged: {}", PathToUtf8(file),
                                       parsed.error().description()));
  }
  const toml::table& root = parsed.table();
  const auto install = root["install"];
  if (install["version"].value_or(0) != kRecordVersion) {
    return std::unexpected(std::format("{} has an unknown version", PathToUtf8(file)));
  }
  InstallRecord record;
  const auto kind = InstallKindFromName(install["kind"].value_or(std::string()));
  if (!kind) return std::unexpected(std::format("{} has an unknown kind", PathToUtf8(file)));
  record.kind = *kind;
  record.game_path = PathFromUtf8(install["game_path"].value_or(std::string()));
  record.source = PathFromUtf8(install["source"].value_or(std::string()));
  record.manifest_id = install["manifest_id"].value_or(std::string());
  record.files = static_cast<uint64_t>(install["files"].value_or(int64_t{0}));
  record.bytes = static_cast<uint64_t>(install["bytes"].value_or(int64_t{0}));
  record.override_accepted = install["override_accepted"].value_or(false);
  record.mismatched = FromArray(install["mismatched"]);
  record.missing = FromArray(install["missing"]);
  record.stamp_size = static_cast<uint64_t>(install["stamp_size"].value_or(int64_t{0}));
  record.stamp_time = install["stamp_time"].value_or(int64_t{0});
  record.installed_at = install["installed_at"].value_or(std::string());
  if (record.game_path.empty()) {
    return std::unexpected(std::format("{} names no game path", PathToUtf8(file)));
  }
  return record;
}

std::expected<void, std::string> InstallRecord::Save(const fs::path& file) const {
  toml::table install{
      {"version", kRecordVersion},
      {"kind", std::string(InstallKindName(kind))},
      {"game_path", PathToUtf8(game_path)},
      {"source", PathToUtf8(source)},
      {"manifest_id", manifest_id},
      {"files", static_cast<int64_t>(files)},
      {"bytes", static_cast<int64_t>(bytes)},
      {"override_accepted", override_accepted},
      {"mismatched", ToArray(mismatched)},
      {"missing", ToArray(missing)},
      {"stamp_size", static_cast<int64_t>(stamp_size)},
      {"stamp_time", stamp_time},
      {"installed_at", installed_at},
  };
  toml::table root{{"install", install}};
  std::ostringstream out;
  out << "# Written by the EatLeadRecomp install wizard. Run the wizard again to change it.\n"
      << root << "\n";
  return WriteFileAtomic(file, out.str());
}

HealthReport CheckInstall(const std::optional<InstallRecord>& record,
                          const DiscManifest& manifest) {
  if (!record) return {InstallHealth::kNotInstalled, ""};
  std::error_code ec;
  const fs::path& game = record->game_path;
  switch (record->kind) {
    case InstallKind::kCopy:
    case InstallKind::kFolder: {
      if (!fs::is_directory(game, ec)) {
        return {InstallHealth::kGameMissing,
                std::format("The game folder {} can't be found.", PathToUtf8(game))};
      }
      if (record->kind == InstallKind::kCopy && !HasInstallMarker(game)) {
        return {FindPartialInstall(game).present ? InstallHealth::kIncomplete
                                                 : InstallHealth::kChanged,
                "The installation didn't finish."};
      }
      // Only the entry file is opened; listing the whole folder isn't needed.
      const ManifestFile* expected = manifest.EntryFile();
      const fs::path entry_path = game / PathFromUtf8(manifest.Entry());
      auto data = ReadWholeFile(entry_path);
      if (!data) return {InstallHealth::kChanged, std::format("{} is missing.", manifest.Entry())};
      if (!expected || data->size() != expected->size || !expected->Accepts(HashXxh3(*data))) {
        return {InstallHealth::kChanged, std::format("{} has changed.", manifest.Entry())};
      }
      return {InstallHealth::kOk, ""};
    }
    case InstallKind::kImage: {
      const uint64_t size = fs::file_size(game, ec);
      if (ec) {
        return {InstallHealth::kGameMissing,
                std::format("The disc image {} can't be found.", PathToUtf8(game))};
      }
      if (size != record->stamp_size || FileStamp(game) != record->stamp_time) {
        return {InstallHealth::kChanged, "The disc image has changed since it was checked."};
      }
      auto image = DiscImageSource::Open(game);
      if (!image) return {InstallHealth::kChanged, image.error()};
      std::string detail;
      if (!EntryMatches(**image, manifest, &detail)) return {InstallHealth::kChanged, detail};
      return {InstallHealth::kOk, ""};
    }
  }
  return {InstallHealth::kNotInstalled, ""};
}

}  // namespace eatlead::launcher
