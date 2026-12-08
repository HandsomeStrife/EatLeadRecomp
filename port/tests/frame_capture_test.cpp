// Tests for port/src/eatlead_frame_capture.{h,cpp}: the fetch constant decode, reading a tiled or
// linear frontbuffer from (fake) guest memory, texel formats and endian swaps, and the PNG writer.
// Run with port/tests/run_unit_tests.sh; `frame_capture_test OUT.png` also writes a test PNG.
// test-sources: eatlead_frame_capture.cpp

#include "eatlead_frame_capture.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace eatlead::capture;

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  }
}

std::array<uint32_t, 6> Fetch(uint32_t base, uint32_t w, uint32_t h, uint32_t pitch, bool tiled,
                              uint32_t format, uint32_t endian,
                              uint32_t swizzle = kSwizzleRgba) {
  std::array<uint32_t, 6> words{};
  words[0] = 2u | ((pitch >> 5) << 22) | (tiled ? 1u << 31 : 0u);
  words[1] = format | (endian << 6) | base;
  words[2] = (w - 1) | ((h - 1) << 13);
  words[3] = 1u | (swizzle << 1);  // num_format in bit 0
  return words;
}

void TestDecode() {
  const Frontbuffer fb = DecodeFetch(Fetch(0x1E5F0000, 1280, 720, 1280, true, 6, 2));
  Check(fb.base == 0x1E5F0000, "base");
  Check(fb.width == 1280 && fb.height == 720, "size");
  Check(fb.pitch == 1280 && fb.tiled, "pitch and tiling");
  Check(fb.format == kFormat8888 && fb.endian == 2, "format and endian");
  Check(fb.swizzle == kSwizzleRgba, "swizzle");
  const uint32_t zyxw = 2 | (1 << 3) | (0 << 6) | (3 << 9);
  const Frontbuffer bgra = DecodeFetch(Fetch(0x1E5F0000, 1280, 720, 1280, true, 6, 0, zyxw));
  Check(bgra.swizzle == zyxw, "swizzle from dword 3 bits 1-12");
  Check(Describe(bgra).ends_with("swizzle ZYXW"), "Describe names the swizzle");
}

void TestTexel() {
  const uint8_t bytes[4] = {0x11, 0x22, 0x33, 0x44};
  uint8_t rgb[3];
  TexelToRgb(bytes, kFormat8888, 0, kSwizzleRgba, rgb);
  Check(rgb[0] == 0x11 && rgb[1] == 0x22 && rgb[2] == 0x33, "8888, no swap");
  TexelToRgb(bytes, kFormat8888, 2, kSwizzleRgba, rgb);
  Check(rgb[0] == 0x44 && rgb[1] == 0x33 && rgb[2] == 0x22, "8888, 8in32");
  TexelToRgb(bytes, kFormat8888, 1, kSwizzleRgba, rgb);
  Check(rgb[0] == 0x22 && rgb[1] == 0x11 && rgb[2] == 0x44, "8888, 8in16");
  TexelToRgb(bytes, kFormat8888, 3, kSwizzleRgba, rgb);
  Check(rgb[0] == 0x33 && rgb[1] == 0x44 && rgb[2] == 0x11, "8888, 16in32");
  // A BGRA frontbuffer (blue in the low byte) read through ZYXW: red and blue swap back.
  const uint8_t bgra_red[4] = {0x00, 0x00, 0xFF, 0xFF};  // B G R A in memory
  TexelToRgb(bgra_red, kFormat8888, 0, 2 | (1 << 3) | (0 << 6) | (3 << 9), rgb);
  Check(rgb[0] == 0xFF && rgb[1] == 0 && rgb[2] == 0, "8888 ZYXW: red stays red");
  TexelToRgb(bytes, kFormat8888, 0, 4 | (5 << 3) | (3 << 6), rgb);
  Check(rgb[0] == 0 && rgb[1] == 255 && rgb[2] == 0x44, "swizzle constants 0 and 1, and W");
  // 2:10:10:10 white, big endian in memory (8in32).
  const uint32_t white = 0xFFFFFFFFu;
  uint8_t be[4] = {static_cast<uint8_t>(white >> 24), static_cast<uint8_t>(white >> 16),
                   static_cast<uint8_t>(white >> 8), static_cast<uint8_t>(white)};
  TexelToRgb(be, kFormat2101010, 2, kSwizzleRgba, rgb);
  Check(rgb[0] == 255 && rgb[1] == 255 && rgb[2] == 255, "2101010 white");
  const uint32_t red = 0x3FF;  // R = all ones
  uint8_t be_red[4] = {0, 0, static_cast<uint8_t>(red >> 8), static_cast<uint8_t>(red)};
  TexelToRgb(be_red, kFormat2101010, 2, kSwizzleRgba, rgb);
  Check(rgb[0] == 255 && rgb[1] == 0 && rgb[2] == 0, "2101010 red");
}

// Fake guest memory: one block at the 0xA0000000 view of `base`.
struct Memory {
  uint32_t start;
  std::vector<uint8_t> bytes;
  const uint8_t* operator()(uint32_t address) const {
    if (address < start || address - start >= bytes.size()) {
      return nullptr;
    }
    return bytes.data() + (address - start);
  }
};

void TestRead(bool tiled) {
  const uint32_t w = 40, h = 20, pitch = 64, base = 0x00100000;
  const uint32_t rows = tiled ? 32 : h;
  Memory memory{0xA0000000u + base, std::vector<uint8_t>(pitch * rows * 4, 0)};
  // Each texel holds its own coordinates: R = x, G = y, B = 7 (no swap).
  for (uint32_t y = 0; y < h; ++y) {
    for (uint32_t x = 0; x < w; ++x) {
      const uint32_t o = tiled ? TiledOffset(x, y, pitch) : (y * pitch + x) * 4;
      memory.bytes[o] = static_cast<uint8_t>(x);
      memory.bytes[o + 1] = static_cast<uint8_t>(y);
      memory.bytes[o + 2] = 7;
    }
  }
  std::string error;
  const auto frame = Read(DecodeFetch(Fetch(base, w, h, pitch, tiled, 6, 0)),
                          [&](uint32_t a) { return memory(a); }, &error);
  Check(frame.has_value(), tiled ? "tiled read" : "linear read");
  if (!frame) {
    std::printf("  %s\n", error.c_str());
    return;
  }
  bool exact = frame->width == w && frame->height == h;
  for (uint32_t y = 0; y < h && exact; ++y) {
    for (uint32_t x = 0; x < w; ++x) {
      const uint8_t* p = &frame->rgb[(y * w + x) * 3];
      exact = exact && p[0] == x && p[1] == y && p[2] == 7;
    }
  }
  Check(exact, tiled ? "tiled frame untiles to the right pixels" : "linear frame reads right");
}

void TestViewAddress() {
  // The game's fetch holds a 0xE0000000-view address; it must be read there, not offset again.
  const uint32_t w = 32, h = 32, pitch = 32, base = 0xFECFB000u;
  Memory memory{base, std::vector<uint8_t>(pitch * h * 4, 0x80)};
  std::string error;
  const auto frame = Read(DecodeFetch(Fetch(base, w, h, pitch, true, 6, 0)),
                          [&](uint32_t a) { return memory(a); }, &error);
  Check(frame.has_value() && frame->rgb[0] == 0x80, "view address read as given");
}

void TestReadErrors() {
  Memory memory{0xA0000000u, std::vector<uint8_t>(64, 0)};
  std::string error;
  Check(!Read(DecodeFetch(Fetch(0x1000, 1280, 720, 1280, true, 6, 2)),
              [&](uint32_t a) { return memory(a); }, &error),
        "unmapped frontbuffer fails");
  Check(!error.empty(), "with a reason");
  Check(!Read(DecodeFetch(Fetch(0, 16, 16, 32, false, 0x12, 0)),
              [&](uint32_t a) { return memory(a); }, &error),
        "unsupported format fails");
}

void TestTiling() {
  std::set<uint32_t> offsets;
  for (uint32_t y = 0; y < 64; ++y) {
    for (uint32_t x = 0; x < 128; ++x) {
      offsets.insert(TiledOffset(x, y, 128));
    }
  }
  Check(offsets.size() == 64 * 128 && *offsets.rbegin() < 128 * 64 * 4, "tiling is a permutation");
}

uint32_t Be32(const std::vector<uint8_t>& d, size_t at) {
  return (uint32_t(d[at]) << 24) | (uint32_t(d[at + 1]) << 16) | (uint32_t(d[at + 2]) << 8) | d[at + 3];
}

void TestPng(const char* out_path) {
  Frame frame{300, 250, kFormat8888, true, {}};
  frame.rgb.resize(300 * 250 * 3);
  for (uint32_t y = 0; y < 250; ++y) {
    for (uint32_t x = 0; x < 300; ++x) {
      uint8_t* p = &frame.rgb[(y * 300 + x) * 3];
      p[0] = static_cast<uint8_t>(x);
      p[1] = static_cast<uint8_t>(y);
      p[2] = static_cast<uint8_t>((x / 30 + y / 25) % 2 ? 255 : 0);
    }
  }
  const std::vector<uint8_t> png = EncodePng(frame);
  Check(png.size() > 300 * 250 * 3 && std::memcmp(png.data(), "\x89PNG\r\n\x1A\n", 8) == 0,
        "PNG signature and size");
  Check(Be32(png, 8) == 13 && std::memcmp(&png[12], "IHDR", 4) == 0 && Be32(png, 16) == 300 &&
            Be32(png, 20) == 250,
        "IHDR");
  Check(std::memcmp(&png[png.size() - 8], "IEND", 4) == 0, "IEND last");
  if (out_path) {
    WritePng(out_path, frame);
  }
}

}  // namespace

int main(int argc, char** argv) {
  TestDecode();
  TestTexel();
  TestTiling();
  TestRead(true);
  TestRead(false);
  TestViewAddress();
  TestReadErrors();
  TestPng(argc > 1 ? argv[1] : nullptr);
  if (g_failures == 0) {
    std::printf("frame_capture_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
