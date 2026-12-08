// eatlead launcher tests - a synthetic "game" and its manifest

#pragma once

#include <map>
#include <string>
#include <vector>

#include "core/disc_manifest.h"
#include "test.h"

namespace test {

inline constexpr uint32_t kTitle = 0x445007EB;

using FileMap = std::map<std::string, std::vector<uint8_t>>;

/** A small fake disc: an executable, nested folders, a large file, and a skipped folder. */
inline FileMap FakeGame(size_t big_size = 3 << 20) {
  return {
      {"default.xex", FakeXex(kTitle, 64 * 1024)},
      {"Maps/A.map", Pattern(10000, 2)},
      {"Maps/B.map", Pattern(1, 3)},
      {"Regions/eng/strings.bin", Pattern(5000, 4)},
      {"Regions/big.rgn", Pattern(big_size, 5)},
      {"Sounds/empty.str", {}},
      {"$SystemUpdate/su.bin", Pattern(100, 6)},
  };
}

inline eatlead::launcher::DiscManifest ManifestFor(const FileMap& files) {
  using namespace eatlead::launcher;
  DiscManifest manifest;
  manifest.SetHeader("test-r1", kTitle, "Eat Lead: The Return of Matt Hazard", "default.xex");
  manifest.AddSkip("$SystemUpdate/");
  for (const auto& [path, data] : files) {
    if (manifest.IsSkipped(path)) continue;
    manifest.AddFile({path, data.size(), {HashXxh3(data)}});
  }
  return manifest;
}

}  // namespace test
