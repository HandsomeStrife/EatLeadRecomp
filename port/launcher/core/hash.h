// eatlead launcher - hashing: XXH3-128 for game files, SHA-256 for release files

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace eatlead::launcher {

/** An XXH3-128 hash. Hex form is the canonical big-endian one, high half first. */
struct Hash128 {
  uint64_t high = 0;
  uint64_t low = 0;

  bool operator==(const Hash128&) const = default;
  std::string Hex() const;
  static std::optional<Hash128> FromHex(std::string_view text);
};

/** Streaming XXH3-128. */
class Xxh3Hasher {
 public:
  Xxh3Hasher();
  ~Xxh3Hasher();
  Xxh3Hasher(const Xxh3Hasher&) = delete;
  Xxh3Hasher& operator=(const Xxh3Hasher&) = delete;

  void Reset();
  void Update(const void* data, size_t size);
  Hash128 Final() const;

 private:
  struct State;
  std::unique_ptr<State> state_;
};

Hash128 HashXxh3(std::span<const uint8_t> data);

/** XXH3-64, the hash ReXGlue uses for shader microcode. */
uint64_t HashXxh3_64(std::span<const uint8_t> data);

using Sha256Digest = std::array<uint8_t, 32>;

/** Streaming SHA-256 (FIPS 180-4). */
class Sha256 {
 public:
  Sha256();
  void Update(const void* data, size_t size);
  Sha256Digest Final();

 private:
  void Block(const uint8_t* block);

  std::array<uint32_t, 8> h_;
  std::array<uint8_t, 64> buffer_{};
  size_t buffered_ = 0;
  uint64_t length_ = 0;
};

Sha256Digest HashSha256(std::span<const uint8_t> data);

std::string ToHex(std::span<const uint8_t> bytes);
std::optional<Sha256Digest> Sha256FromHex(std::string_view text);

}  // namespace eatlead::launcher
