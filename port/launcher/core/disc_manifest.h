// eatlead launcher - the known-good disc manifest: paths, sizes and XXH3-128 hashes, never bytes

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "hash.h"

namespace eatlead::launcher {

struct ManifestFile {
  std::string path;  ///< Relative, '/' separated, disc case.
  uint64_t size = 0;
  std::vector<Hash128> hashes;  ///< Any of these is accepted.

  bool Accepts(const Hash128& hash) const;
};

/**
 * Text format, one record per line, '#' starts a comment:
 *   manifest 1
 *   id 445007EB-r1
 *   title 445007EB
 *   name Eat Lead: The Return of Matt Hazard
 *   skip $SystemUpdate/          (prefix not installed, repeatable)
 *   entry default.xex            (the executable the port is compiled from)
 *   file <size> <hash>[,<hash>...] <path>
 */
class DiscManifest {
 public:
  static std::expected<DiscManifest, std::string> Parse(std::string_view text);
  std::string Serialize() const;

  const std::string& Id() const { return id_; }
  uint32_t TitleId() const { return title_id_; }
  const std::string& Name() const { return name_; }
  const std::string& Entry() const { return entry_; }
  const std::vector<std::string>& SkipPrefixes() const { return skip_; }
  const std::vector<ManifestFile>& Files() const { return files_; }
  uint64_t TotalBytes() const { return total_bytes_; }

  /** Finds a file by path, ignoring ASCII case. */
  const ManifestFile* Find(std::string_view path) const;
  const ManifestFile* EntryFile() const { return Find(entry_); }
  /** True when the path is under a skipped prefix (not installed). */
  bool IsSkipped(std::string_view path) const;

  // Building, for the manifest tool.
  void SetHeader(std::string id, uint32_t title_id, std::string name, std::string entry);
  void AddSkip(std::string prefix) { skip_.push_back(std::move(prefix)); }
  void AddFile(ManifestFile file);

 private:
  std::string id_;
  uint32_t title_id_ = 0;
  std::string name_;
  std::string entry_ = "default.xex";
  std::vector<std::string> skip_;
  std::vector<ManifestFile> files_;
  std::unordered_map<std::string, size_t> index_;  ///< Lowercase path to files_ index.
  uint64_t total_bytes_ = 0;
};

/** The manifest compiled into the exe (port/data/disc_445007EB.txt). */
const DiscManifest& BuiltinManifest();

}  // namespace eatlead::launcher
