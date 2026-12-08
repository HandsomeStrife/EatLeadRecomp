// eatlead launcher tests - harness and synthetic image builders

#include <algorithm>
#include <chrono>
#include <exception>
#include <fstream>
#include <set>

#include "test.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace test {

namespace {

int g_failures = 0;
const char* g_current = "";
std::filesystem::path g_temp_root;

void PutLe16(std::vector<uint8_t>& out, size_t at, uint16_t v) {
  out[at] = uint8_t(v);
  out[at + 1] = uint8_t(v >> 8);
}
void PutLe32(std::vector<uint8_t>& out, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) out[at + i] = uint8_t(v >> (i * 8));
}
void PutBe32(std::vector<uint8_t>& out, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) out[at + i] = uint8_t(v >> (24 - i * 8));
}

}  // namespace

std::vector<Case>& Registry() {
  static std::vector<Case> cases;
  return cases;
}

void Fail(const char* file, int line, const std::string& what) {
  ++g_failures;
  std::fprintf(stderr, "  FAIL %s (%s:%d): %s\n", g_current, file, line, what.c_str());
}

PinnedFile::PinnedFile(const std::filesystem::path& file) : file_(file) {
#ifdef _WIN32
  HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle != INVALID_HANDLE_VALUE) {
    handle_ = reinterpret_cast<intptr_t>(handle);
    pinned_ = true;
  }
#else
  std::error_code ec;
  std::filesystem::permissions(file.parent_path(),
                               std::filesystem::perms::owner_write | std::filesystem::perms::group_write |
                                   std::filesystem::perms::others_write,
                               std::filesystem::perm_options::remove, ec);
  // Proved, not assumed: root (or a filesystem without permissions) ignores a read-only folder.
  const std::filesystem::path probe = file.parent_path() / ".pin-probe";
  std::FILE* created = ec ? nullptr : std::fopen(probe.c_str(), "wb");
  if (created) {
    std::fclose(created);
    std::filesystem::remove(probe, ec);
  }
  pinned_ = !ec && !created && std::filesystem::exists(file, ec);
#endif
}

PinnedFile::~PinnedFile() {
#ifdef _WIN32
  if (handle_ != -1) CloseHandle(reinterpret_cast<HANDLE>(handle_));
#else
  std::error_code ec;
  std::filesystem::permissions(file_.parent_path(), std::filesystem::perms::owner_write,
                               std::filesystem::perm_options::add, ec);
#endif
}

std::filesystem::path TempDir(const std::string& name) {
  const auto dir = g_temp_root / name;
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir;
}

void WriteBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

std::vector<uint8_t> ReadBytes(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

std::vector<uint8_t> Pattern(size_t size, uint32_t seed) {
  std::vector<uint8_t> out(size);
  uint32_t x = seed * 2654435761u + 1;
  for (auto& b : out) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    b = uint8_t(x);
  }
  return out;
}

std::vector<uint8_t> FakeXex(uint32_t title_id, size_t size, uint32_t seed) {
  std::vector<uint8_t> xex = Pattern(std::max<size_t>(size, 256), seed);
  std::memcpy(xex.data(), "XEX2", 4);
  PutBe32(xex, 20, 1);           // One optional header record.
  PutBe32(xex, 24, 0x00040006);  // Execution info...
  PutBe32(xex, 28, 0x40);        // ...at offset 0x40.
  PutBe32(xex, 0x40, 0x12345678);  // media id
  PutBe32(xex, 0x44, 1);           // version
  PutBe32(xex, 0x48, 0);           // base version
  PutBe32(xex, 0x4C, title_id);
  return xex;
}

std::vector<uint8_t> BuildXiso(const std::map<std::string, std::vector<uint8_t>>& files,
                               uint64_t partition_offset) {
  constexpr size_t kSector = 2048;
  // Collect directories (each with its direct children).
  struct Child {
    std::string name;
    bool dir;
    std::string full;
  };
  std::map<std::string, std::vector<Child>> dirs;  // "" is the root; keys end without '/'.
  dirs[""];
  for (const auto& [path, data] : files) {
    std::string parent;
    size_t start = 0;
    while (true) {
      const size_t slash = path.find('/', start);
      const std::string name = path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
      const std::string full = parent.empty() ? name : parent + "/" + name;
      auto& children = dirs[parent];
      if (std::none_of(children.begin(), children.end(), [&](const Child& c) { return c.name == name; })) {
        children.push_back({name, slash != std::string::npos, full});
      }
      if (slash == std::string::npos) break;
      dirs[full];
      parent = full;
      start = slash + 1;
    }
  }
  // Size each directory table: entries chained through their right pointers.
  std::map<std::string, size_t> table_size;
  for (const auto& [dir, children] : dirs) {
    size_t size = 0;
    for (const Child& child : children) size += (14 + child.name.size() + 3) & ~size_t(3);
    table_size[dir] = size;
  }
  // Lay out: sector 32 is the volume descriptor, then tables, then files.
  uint64_t next_sector = 33;
  std::map<std::string, uint64_t> sector_of;
  for (const auto& [dir, size] : table_size) {
    sector_of["dir:" + dir] = next_sector;
    next_sector += (size + kSector - 1) / kSector;
  }
  for (const auto& [path, data] : files) {
    sector_of["file:" + path] = next_sector;
    next_sector += std::max<uint64_t>(1, (data.size() + kSector - 1) / kSector);
  }
  std::vector<uint8_t> image(partition_offset + next_sector * kSector, 0);
  const size_t vd = partition_offset + 32 * kSector;
  std::memcpy(image.data() + vd, "MICROSOFT*XBOX*MEDIA", 20);
  PutLe32(image, vd + 20, uint32_t(sector_of["dir:"]));
  PutLe32(image, vd + 24, uint32_t(table_size[""]));
  std::memcpy(image.data() + vd + 0x7EC, "MICROSOFT*XBOX*MEDIA", 20);
  for (const auto& [dir, children] : dirs) {
    size_t at = partition_offset + sector_of["dir:" + dir] * kSector;
    size_t offset = 0;
    for (size_t i = 0; i < children.size(); ++i) {
      const Child& child = children[i];
      const size_t entry_size = (14 + child.name.size() + 3) & ~size_t(3);
      const uint16_t right = i + 1 < children.size() ? uint16_t((offset + entry_size) / 4) : 0;
      PutLe16(image, at + offset, 0);
      PutLe16(image, at + offset + 2, right);
      if (child.dir) {
        PutLe32(image, at + offset + 4, uint32_t(sector_of["dir:" + child.full]));
        PutLe32(image, at + offset + 8, uint32_t(table_size[child.full]));
        image[at + offset + 12] = 0x10;
      } else {
        PutLe32(image, at + offset + 4, uint32_t(sector_of["file:" + child.full]));
        PutLe32(image, at + offset + 8, uint32_t(files.at(child.full).size()));
        image[at + offset + 12] = 0x80;
      }
      image[at + offset + 13] = uint8_t(child.name.size());
      std::memcpy(image.data() + at + offset + 14, child.name.data(), child.name.size());
      offset += entry_size;
    }
  }
  for (const auto& [path, data] : files) {
    if (data.empty()) continue;
    std::memcpy(image.data() + partition_offset + sector_of["file:" + path] * kSector, data.data(), data.size());
  }
  return image;
}

std::vector<uint8_t> BuildIso9660(const std::string& volume_id, size_t total_size) {
  std::vector<uint8_t> image(total_size, 0);
  const size_t pvd = 16 * 2048;
  image[pvd] = 1;
  std::memcpy(image.data() + pvd + 1, "CD001", 5);
  std::memset(image.data() + pvd + 40, ' ', 32);
  std::memcpy(image.data() + pvd + 40, volume_id.data(), std::min<size_t>(32, volume_id.size()));
  return image;
}

}  // namespace test

int main(int argc, char** argv) {
  test::g_temp_root = std::filesystem::temp_directory_path() /
                      std::format("eatlead-launcher-tests-{}", static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::remove_all(test::g_temp_root);
  std::filesystem::create_directories(test::g_temp_root);
  const char* filter = argc > 1 ? argv[1] : nullptr;
  int run = 0;
  for (const test::Case& c : test::Registry()) {
    if (filter && !std::strstr(c.name, filter)) continue;
    test::g_current = c.name;
    const int before = test::g_failures;
    // An exception (a std::filesystem call without an error_code, say) fails this test only,
    // with its message, rather than ending the run with no summary.
    try {
      c.fn();
    } catch (const std::exception& e) {
      test::Fail(__FILE__, __LINE__, std::string("uncaught exception: ") + e.what());
    } catch (...) {
      test::Fail(__FILE__, __LINE__, "uncaught exception");
    }
    ++run;
    std::fprintf(stderr, "%s %s\n", test::g_failures == before ? "ok  " : "FAIL", c.name);
  }
  std::filesystem::remove_all(test::g_temp_root);
  std::fprintf(stderr, "%d tests, %d failures\n", run, test::g_failures);
  return test::g_failures ? 1 : 0;
}
