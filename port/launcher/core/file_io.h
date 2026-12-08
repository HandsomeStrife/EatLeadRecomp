// eatlead launcher - small file helpers: 64-bit reads, atomic writes, UTF-8 paths

#pragma once

#include <cstdint>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace eatlead::launcher {

namespace fs = std::filesystem;

std::string PathToUtf8(const fs::path& path);
fs::path PathFromUtf8(std::string_view text);

/** A read-only file with 64-bit offsets. Not thread safe. */
class FileReader {
 public:
  FileReader() = default;
  ~FileReader();
  FileReader(FileReader&& other) noexcept;
  FileReader& operator=(FileReader&& other) noexcept;
  FileReader(const FileReader&) = delete;
  FileReader& operator=(const FileReader&) = delete;

  /** Opens a file. Returns an error text on failure. */
  std::expected<void, std::string> Open(const fs::path& path);
  void Close();
  bool IsOpen() const { return file_ != nullptr; }
  uint64_t Size() const { return size_; }

  /** Reads exactly size bytes at offset. False on a short read or an error. */
  bool ReadAt(uint64_t offset, void* buffer, size_t size);

 private:
  std::FILE* file_ = nullptr;
  uint64_t size_ = 0;
  uint64_t position_ = UINT64_MAX;
};

/** A write-only file, created or truncated. */
class FileWriter {
 public:
  FileWriter() = default;
  ~FileWriter();
  FileWriter(const FileWriter&) = delete;
  FileWriter& operator=(const FileWriter&) = delete;

  std::expected<void, std::string> Create(const fs::path& path);
  std::expected<void, std::string> OpenAppend(const fs::path& path);
  bool Write(const void* data, size_t size);
  /** Flushes the C buffer and asks the OS to persist the file. */
  bool Sync();
  bool Close();
  bool IsOpen() const { return file_ != nullptr; }

 private:
  std::FILE* file_ = nullptr;
};

std::expected<std::vector<uint8_t>, std::string> ReadWholeFile(const fs::path& path,
                                                               uint64_t max_size = 64ull << 20);
std::expected<std::string, std::string> ReadTextFile(const fs::path& path,
                                                     uint64_t max_size = 64ull << 20);

/** Writes to a temporary file next to the target, syncs it, then renames it over the target. */
std::expected<void, std::string> WriteFileAtomic(const fs::path& path, std::string_view contents);

/** The last OS error as text, for messages. */
std::string LastErrorText();

/** Case-insensitive ASCII compare, as XDVDFS and Windows compare names. */
bool EqualsNoCase(std::string_view a, std::string_view b);
std::string ToLowerAscii(std::string_view text);

}  // namespace eatlead::launcher
