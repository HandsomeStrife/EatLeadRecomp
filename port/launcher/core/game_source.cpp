// eatlead launcher - game sources
//
// XDVDFS layout (the public format, as used by the Xbox and Xbox 360):
//   The volume descriptor sits 32 sectors into the game partition. It starts and ends with
//   "MICROSOFT*XBOX*MEDIA" and holds the root directory's sector and size (little endian).
//   A directory is a binary tree of entries: u16 left and u16 right child offsets in dwords
//   (0 means none), u32 start sector, u32 size, u8 attributes (0x10 = directory), u8 name length,
//   then the name. Entries are dword aligned. Sectors are relative to the partition start.

#include "game_source.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <unordered_set>

#include "hash.h"
#include "safe_path.h"

namespace eatlead::launcher {

namespace {

constexpr std::string_view kMagic = "MICROSOFT*XBOX*MEDIA";
// Game partition offsets: plain XISO, and the XGD1/XGD2/XGD3 layouts of full disc images. The
// same list as Xenia's disc image device, plus the XGD1 Redump offset for original Xbox discs.
constexpr std::array<uint64_t, 6> kPartitionOffsets = {0x00000000, 0x0000FB20, 0x00020600,
                                                       0x02080000, 0x0FD90000, 0x18300000};
constexpr uint64_t kMaxDirectorySize = 32ull << 20;
constexpr int kMaxDepth = 32;
constexpr size_t kMaxFiles = 200000;

uint16_t Le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t Le32(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

}  // namespace

const SourceFile* GameSource::Find(std::string_view path) const {
  for (const SourceFile& file : Files()) {
    if (EqualsNoCase(file.path, path)) return &file;
  }
  return nullptr;
}

std::optional<uint64_t> FindXdvdfsPartition(FileReader& reader) {
  char magic[20];
  for (const uint64_t offset : kPartitionOffsets) {
    if (reader.ReadAt(offset + 32 * kSectorSize, magic, sizeof(magic)) &&
        std::memcmp(magic, kMagic.data(), kMagic.size()) == 0) {
      return offset;
    }
  }
  return std::nullopt;
}

std::expected<std::unique_ptr<DiscImageSource>, std::string> DiscImageSource::Open(
    const fs::path& path) {
  auto source = std::unique_ptr<DiscImageSource>(new DiscImageSource());
  if (auto opened = source->reader_.Open(path); !opened) {
    return std::unexpected(opened.error());
  }
  const auto partition = FindXdvdfsPartition(source->reader_);
  if (!partition) {
    return std::unexpected(std::string("no Xbox file system (XDVDFS) in the image"));
  }
  source->partition_ = *partition;

  uint8_t descriptor[kSectorSize];
  if (!source->reader_.ReadAt(*partition + 32 * kSectorSize, descriptor, sizeof(descriptor))) {
    return std::unexpected(std::string("can't read the volume descriptor"));
  }
  const uint32_t root_sector = Le32(descriptor + 20);
  const uint32_t root_size = Le32(descriptor + 24);

  struct Pending {
    uint64_t table_offset;
    uint32_t table_size;
    std::string prefix;
    int depth;
  };
  std::vector<Pending> pending = {{*partition + uint64_t(root_sector) * kSectorSize, root_size, "", 0}};
  std::unordered_set<uint64_t> visited_tables;
  std::vector<uint8_t> table;
  bool first_table = true;

  while (!pending.empty()) {
    Pending dir = std::move(pending.back());
    pending.pop_back();
    if (dir.table_size == 0) continue;  // An empty directory.
    if (dir.table_size > kMaxDirectorySize || dir.depth > kMaxDepth ||
        !visited_tables.insert(dir.table_offset).second) {
      return std::unexpected(std::string("the directory tree is damaged"));
    }
    table.resize(dir.table_size);
    if (!source->reader_.ReadAt(dir.table_offset, table.data(), table.size())) {
      return std::unexpected(std::string("the image ends inside a directory (incomplete image?)"));
    }
    if (first_table) {
      source->root_stamp_ = HashXxh3(table).Hex();
      first_table = false;
    }
    // Walk the binary tree by dword offsets.
    std::vector<uint32_t> stack = {0};
    std::unordered_set<uint32_t> seen;
    while (!stack.empty()) {
      const uint32_t entry_offset = stack.back();
      stack.pop_back();
      if (!seen.insert(entry_offset).second) {
        return std::unexpected(std::string("the directory tree is damaged"));
      }
      if (uint64_t(entry_offset) + 14 > table.size()) {
        return std::unexpected(std::string("the directory tree is damaged"));
      }
      const uint8_t* entry = table.data() + entry_offset;
      const uint16_t left = Le16(entry);
      const uint16_t right = Le16(entry + 2);
      if (left == 0xFFFF && right == 0xFFFF) continue;  // Sector padding.
      const uint32_t sector = Le32(entry + 4);
      const uint32_t size = Le32(entry + 8);
      const uint8_t attributes = entry[12];
      const uint8_t name_length = entry[13];
      if (uint64_t(entry_offset) + 14 + name_length > table.size() || name_length == 0) {
        return std::unexpected(std::string("the directory tree is damaged"));
      }
      std::string name(reinterpret_cast<const char*>(entry + 14), name_length);
      // Only names that break the reader are refused here. A name that is merely unsafe on
      // Windows ("C:x", "nul") is never installed: only manifest files are copied, and every
      // target path goes through ContainedPath. So an odd extra file can't reject a good image.
      if (!IsReadableName(name)) {
        return std::unexpected(std::string("the disc image is damaged (a file name can't be read)"));
      }
      if (left) stack.push_back(uint32_t(left) * 4);
      if (right) stack.push_back(uint32_t(right) * 4);

      const uint64_t offset = *partition + uint64_t(sector) * kSectorSize;
      std::string path = dir.prefix + name;
      if (attributes & 0x10) {
        pending.push_back({offset, size, path + "/", dir.depth + 1});
      } else {
        if (source->files_.size() >= kMaxFiles) {
          return std::unexpected(std::string("the image lists too many files"));
        }
        source->extent_end_ = std::max(source->extent_end_, offset + size);
        source->files_.push_back({std::move(path), size, offset, offset});
      }
    }
  }
  std::ranges::sort(source->files_, {}, &SourceFile::order);
  return source;
}

bool DiscImageSource::Read(const SourceFile& file, uint64_t pos, void* buffer, size_t size) {
  if (pos > file.size || size > file.size - pos) return false;
  return reader_.ReadAt(file.offset + pos, buffer, size);
}

std::expected<std::unique_ptr<FolderSource>, std::string> FolderSource::Open(const fs::path& root) {
  auto source = std::unique_ptr<FolderSource>(new FolderSource());
  source->root_ = root;
  std::error_code ec;
  fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
  if (ec) {
    return std::unexpected(std::format("can't read the folder: {}", ec.message()));
  }
  for (; it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) {
      return std::unexpected(std::format("can't read the folder: {}", ec.message()));
    }
    if (!it->is_regular_file(ec)) continue;
    const fs::path relative = it->path().lexically_relative(root);
    std::string path = PathToUtf8(relative);
    std::ranges::replace(path, '\\', '/');
    // Our own install bookkeeping is not game data.
    if (path.starts_with(".eatlead-")) continue;
    const uint64_t size = it->file_size(ec);
    if (ec) continue;
    source->files_.push_back({std::move(path), size, 0, 0});
    if (source->files_.size() > kMaxFiles) {
      return std::unexpected(std::string("the folder has too many files"));
    }
  }
  std::ranges::sort(source->files_, {}, &SourceFile::path);
  for (size_t i = 0; i < source->files_.size(); ++i) source->files_[i].order = i;
  return source;
}

bool FolderSource::Read(const SourceFile& file, uint64_t pos, void* buffer, size_t size) {
  if (open_file_ != &file) {
    reader_.Close();
    open_file_ = nullptr;
    if (!reader_.Open(root_ / PathFromUtf8(file.path))) return false;
    open_file_ = &file;
  }
  return reader_.ReadAt(pos, buffer, size);
}

}  // namespace eatlead::launcher
