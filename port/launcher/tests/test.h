// eatlead launcher tests - a tiny test harness, plus helpers that build synthetic disc images.
// No game data is used anywhere in these tests.

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace test {

struct Case {
  const char* name;
  std::function<void()> fn;
};

std::vector<Case>& Registry();
void Fail(const char* file, int line, const std::string& what);

struct Register {
  Register(const char* name, std::function<void()> fn) { Registry().push_back({name, std::move(fn)}); }
};

/** A fresh, empty temporary folder, removed at the end of the test run. */
std::filesystem::path TempDir(const std::string& name);

void WriteBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes);
std::vector<uint8_t> ReadBytes(const std::filesystem::path& path);

/**
 * Keeps a file from being renamed or deleted until destroyed, the way each system really refuses:
 * on Windows a handle held open without FILE_SHARE_DELETE (a virus scanner, a running program; a
 * read-only attribute wouldn't stop anything), elsewhere its folder made read-only.
 */
class PinnedFile {
 public:
  explicit PinnedFile(const std::filesystem::path& file);
  ~PinnedFile();
  PinnedFile(const PinnedFile&) = delete;
  PinnedFile& operator=(const PinnedFile&) = delete;
  /** False when the pin couldn't be set: the test would prove nothing. */
  bool Pinned() const { return pinned_; }

 private:
  std::filesystem::path file_;
  bool pinned_ = false;
  intptr_t handle_ = -1;
};

/** Deterministic pseudo-random bytes. */
std::vector<uint8_t> Pattern(size_t size, uint32_t seed);

/** A minimal XEX2 header with an execution-info record carrying a title ID. */
std::vector<uint8_t> FakeXex(uint32_t title_id, size_t size, uint32_t seed = 1);

/**
 * Builds an XDVDFS image. Files are given as relative paths with '/'. The partition starts at
 * partition_offset; padding before it is zeros.
 */
std::vector<uint8_t> BuildXiso(const std::map<std::string, std::vector<uint8_t>>& files,
                               uint64_t partition_offset = 0);

/** An ISO 9660 image head: the primary volume descriptor with a volume id. */
std::vector<uint8_t> BuildIso9660(const std::string& volume_id, size_t total_size = 64 * 2048);

}  // namespace test

#define TEST(name)                                     \
  static void test_##name();                           \
  static test::Register register_##name(#name, test_##name); \
  static void test_##name()

#define CHECK(cond)                                              \
  do {                                                           \
    if (!(cond)) test::Fail(__FILE__, __LINE__, "CHECK(" #cond ")"); \
  } while (0)

#define CHECK_EQ(a, b)                                                                     \
  do {                                                                                     \
    const auto& va_ = (a);                                                                 \
    const auto& vb_ = (b);                                                                 \
    if (!(va_ == vb_)) test::Fail(__FILE__, __LINE__, "CHECK_EQ(" #a ", " #b ")");         \
  } while (0)
