// eatlead - the game's presented frame as an image: decodes the frontbuffer texture fetch constant
// the game passes to VdSwap, reads the frontbuffer from guest memory (tiled or linear, 8:8:8:8 or
// 2:10:10:10) and writes PNGs. No SDK dependency; port/tests/frame_capture_test.cpp covers it.

#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace eatlead::capture {

// Xenos texture formats a frontbuffer can have here.
inline constexpr uint32_t kFormat8888 = 6;
inline constexpr uint32_t kFormat2101010 = 7;
// Fetch swizzle: 3 bits a component (R G B A out), each picking 0-3 = X Y Z W, 4 = 0, 5 = 1.
inline constexpr uint32_t kSwizzleRgba = 0 | (1 << 3) | (2 << 6) | (3 << 9);

struct Frontbuffer {
  uint32_t base = 0;   // physical address
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t pitch = 0;  // texels per row
  bool tiled = false;
  uint32_t format = 0;
  uint32_t endian = 0;  // 0 none, 1 8in16, 2 8in32, 3 16in32
  uint32_t swizzle = kSwizzleRgba;
};

// The six dwords of a texture fetch constant, already in host order.
Frontbuffer DecodeFetch(const std::array<uint32_t, 6>& words);

struct Frame {
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t format = 0;
  bool tiled = false;
  std::vector<uint8_t> rgb;  // 3 bytes a pixel, top row first
};

// Guest address -> host pointer, or null when not mapped.
using Translate = std::function<const uint8_t*(uint32_t)>;

// Reads the frontbuffer through the physical views (0xA0000000, then 0xE0000000).
std::optional<Frame> Read(const Frontbuffer& fb, const Translate& translate, std::string* error);

// "base 1E5F0000 1280x720 pitch 1280 tiled format 6 endian 2 swizzle ZYXW", for logs.
std::string Describe(const Frontbuffer& fb);

// Xenos 2D tiling, 32-bit texels: byte offset of (x, y) in a level of `pitch` texels a row.
uint32_t TiledOffset(uint32_t x, uint32_t y, uint32_t pitch);

// One texel's 32 bits as stored, to RGB, through the fetch's endian swap and swizzle.
void TexelToRgb(const uint8_t* texel, uint32_t format, uint32_t endian, uint32_t swizzle,
                uint8_t* rgb);

// An 8-bit RGB PNG (stored deflate blocks: larger files, no compression code).
std::vector<uint8_t> EncodePng(const Frame& frame);
bool WritePng(const std::filesystem::path& path, const Frame& frame);

}  // namespace eatlead::capture
