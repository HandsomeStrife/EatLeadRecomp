// eatlead updater - fetching update.toml and packages: https (WinHTTP) or file:// for testing

#pragma once

#include <atomic>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string>

#include "core/file_io.h"

namespace eatlead::launcher {

class Transport {
 public:
  virtual ~Transport() = default;
  /** Fetches a small resource into memory, failing above max_size. */
  virtual std::expected<std::string, std::string> Fetch(const std::string& url,
                                                        uint64_t max_size) = 0;
  /**
   * Downloads to a file, failing above max_size. progress(done) is called as data arrives;
   * returning false from it cancels.
   */
  virtual std::expected<void, std::string> Download(const std::string& url, const fs::path& file,
                                                    uint64_t max_size,
                                                    const std::function<bool(uint64_t)>& progress) = 0;
};

/** file:// on every platform, plus https on Windows. */
std::unique_ptr<Transport> MakeTransport();

/** Resolves a package name against the folder update.toml came from. Absolute URLs pass through. */
std::string ResolveUrl(const std::string& base, const std::string& name);

}  // namespace eatlead::launcher
