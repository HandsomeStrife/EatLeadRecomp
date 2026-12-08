// eatlead launcher - where game files come from: an Xbox disc image (XDVDFS) or a folder

#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "file_io.h"

namespace eatlead::launcher {

inline constexpr uint64_t kSectorSize = 2048;

struct SourceFile {
  std::string path;     ///< Relative, '/' separated, as on the disc.
  uint64_t size = 0;
  uint64_t offset = 0;  ///< Byte offset in the image; 0 for folder files.
  uint64_t order = 0;   ///< Read order: image offset, or listing order for folders.
};

/** A readable set of game files. Not thread safe; one reader thread at a time. */
class GameSource {
 public:
  virtual ~GameSource() = default;
  virtual const std::vector<SourceFile>& Files() const = 0;
  /** Reads size bytes at pos inside a file. */
  virtual bool Read(const SourceFile& file, uint64_t pos, void* buffer, size_t size) = 0;
  virtual bool IsImage() const = 0;
  const SourceFile* Find(std::string_view path) const;
};

/** Offsets at which an XDVDFS (GDFX) partition may start, in bytes. */
std::optional<uint64_t> FindXdvdfsPartition(FileReader& reader);

/** An Xbox / Xbox 360 disc image. */
class DiscImageSource final : public GameSource {
 public:
  static std::expected<std::unique_ptr<DiscImageSource>, std::string> Open(const fs::path& path);

  const std::vector<SourceFile>& Files() const override { return files_; }
  bool Read(const SourceFile& file, uint64_t pos, void* buffer, size_t size) override;
  bool IsImage() const override { return true; }

  uint64_t PartitionOffset() const { return partition_; }
  uint64_t ImageSize() const { return reader_.Size(); }
  /** The end of the furthest file extent; larger than ImageSize for a truncated image. */
  uint64_t ExtentEnd() const { return extent_end_; }
  /** XXH3-128 of the root directory table, a cheap identity for resume. */
  const std::string& RootStamp() const { return root_stamp_; }

 private:
  FileReader reader_;
  uint64_t partition_ = 0;
  uint64_t extent_end_ = 0;
  std::string root_stamp_;
  std::vector<SourceFile> files_;
};

/** An extracted folder (or a drive). */
class FolderSource final : public GameSource {
 public:
  static std::expected<std::unique_ptr<FolderSource>, std::string> Open(const fs::path& root);

  const std::vector<SourceFile>& Files() const override { return files_; }
  bool Read(const SourceFile& file, uint64_t pos, void* buffer, size_t size) override;
  bool IsImage() const override { return false; }
  const fs::path& Root() const { return root_; }

 private:
  fs::path root_;
  std::vector<SourceFile> files_;
  const SourceFile* open_file_ = nullptr;
  FileReader reader_;
};

}  // namespace eatlead::launcher
