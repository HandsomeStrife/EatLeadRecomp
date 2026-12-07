// eatlead launcher - identify what the player picked, and say clearly what's wrong with it

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "disc_manifest.h"
#include "game_source.h"

namespace eatlead::launcher {

struct XexInfo {
  uint32_t title_id = 0;
  uint32_t media_id = 0;
  uint32_t version = 0;
};

/** Reads the XEX2 header's execution info. The header is not encrypted. */
std::optional<XexInfo> ParseXexHeader(std::span<const uint8_t> header);

enum class ProbeVerdict {
  kOk,
  kNotFound,
  kUnreadable,
  kArchive,
  kPs3,
  kVideoPartitionOnly,
  kNotDiscImage,
  kOriginalXbox,
  kStfsPackage,
  kNoExecutable,
  kWrongGame,
  kUnknownExecutable,
  kTruncated,
};

struct ProbeResult {
  ProbeVerdict verdict = ProbeVerdict::kUnreadable;
  bool is_image = false;
  std::string headline;  ///< One line for the player.
  std::string detail;    ///< What to do about it.
  std::optional<XexInfo> xex;
  /** The opened source when the verdict is kOk. */
  std::unique_ptr<GameSource> source;

  bool Ok() const { return verdict == ProbeVerdict::kOk; }
};

/**
 * Identifies a file or folder against the manifest. A wrong disc is rejected from the first few
 * megabytes, before anything is copied. On kOk the entry executable's size and hash matched.
 */
ProbeResult ProbeSource(const fs::path& path, const DiscManifest& manifest);

}  // namespace eatlead::launcher
