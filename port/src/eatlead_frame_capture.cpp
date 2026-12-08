// eatlead - the game's presented frame as an image. See eatlead_frame_capture.h.

#include "eatlead_frame_capture.h"

#include <algorithm>
#include <cstdio>
#include <fstream>

namespace eatlead::capture {

Frontbuffer DecodeFetch(const std::array<uint32_t, 6>& w) {
  // xe_gpu_texture_fetch_t: dword 0 pitch (texels / 32) at bit 22, tiled at bit 31; dword 1
  // format bits 0-5, endianness 6-7, base address >> 12 at bit 12; dword 2 width - 1 and
  // height - 1, 13 bits each; dword 3 swizzle bits 1-12.
  Frontbuffer fb;
  fb.pitch = ((w[0] >> 22) & 0x1FF) << 5;
  fb.tiled = (w[0] >> 31) & 1;
  fb.format = w[1] & 0x3F;
  fb.endian = (w[1] >> 6) & 3;
  fb.base = w[1] & 0xFFFFF000u;
  fb.width = (w[2] & 0x1FFF) + 1;
  fb.height = ((w[2] >> 13) & 0x1FFF) + 1;
  fb.swizzle = (w[3] >> 1) & 0xFFF;
  return fb;
}

uint32_t TiledOffset(uint32_t ux, uint32_t uy, uint32_t pitch) {
  const int x = static_cast<int>(ux);
  const int y = static_cast<int>(uy);
  constexpr int kLog2Bpp = 2;
  const int macro_y = ((y >> 5) * (static_cast<int>(pitch) >> 5)) << (kLog2Bpp + 7);
  const int micro_y = ((y & 6) << 2) << kLog2Bpp;
  const int outer = macro_y + ((micro_y & ~0xF) << 1) + (micro_y & 0xF) +
                    ((y & 8) << (3 + kLog2Bpp)) + ((y & 1) << 4);
  const int macro_x = (x >> 5) << (kLog2Bpp + 7);
  const int micro_x = (x & 7) << kLog2Bpp;
  const int offset = outer + (macro_x + ((micro_x & ~0xF) << 1) + (micro_x & 0xF));
  return static_cast<uint32_t>(((offset & ~0x1FF) << 3) + ((offset & 0x1C0) << 2) +
                               (offset & 0x3F) + ((y & 16) << 7) +
                               (((((y & 8) >> 2) + (x >> 3)) & 3) << 6));
}

void TexelToRgb(const uint8_t* t, uint32_t format, uint32_t endian, uint32_t swizzle,
                uint8_t* rgb) {
  // As the GPU reads it: the 32 bits loaded in memory order, then the fetch's endian swap, then
  // the format's components from the low bits up, then the swizzle (a BGRA frontbuffer is read
  // through ZYXW).
  uint32_t v = t[0] | (t[1] << 8) | (t[2] << 16) | (static_cast<uint32_t>(t[3]) << 24);
  switch (endian) {
    case 1:
      v = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
      break;
    case 2:
      v = __builtin_bswap32(v);
      break;
    case 3:
      v = (v << 16) | (v >> 16);
      break;
    default:
      break;
  }
  uint8_t c[6];  // X Y Z W, then the constants 0 and 1
  if (format == kFormat2101010) {
    c[0] = static_cast<uint8_t>((v & 0x3FF) >> 2);
    c[1] = static_cast<uint8_t>(((v >> 10) & 0x3FF) >> 2);
    c[2] = static_cast<uint8_t>(((v >> 20) & 0x3FF) >> 2);
    c[3] = static_cast<uint8_t>((v >> 30) * 85);
  } else {
    c[0] = static_cast<uint8_t>(v & 0xFF);
    c[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    c[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    c[3] = static_cast<uint8_t>(v >> 24);
  }
  c[4] = 0;
  c[5] = 255;
  for (int i = 0; i < 3; ++i) {
    rgb[i] = c[std::min<uint32_t>((swizzle >> (i * 3)) & 7, 5)];
  }
}

std::string Describe(const Frontbuffer& fb) {
  char swizzle[5];
  for (int i = 0; i < 4; ++i) {
    swizzle[i] = "XYZW0111"[(fb.swizzle >> (i * 3)) & 7];
  }
  swizzle[4] = 0;
  char text[160];
  std::snprintf(text, sizeof(text), "base %08X %ux%u pitch %u %s format %u endian %u swizzle %s",
                fb.base, fb.width, fb.height, fb.pitch, fb.tiled ? "tiled" : "linear", fb.format,
                fb.endian, swizzle);
  return text;
}

std::optional<Frame> Read(const Frontbuffer& fb, const Translate& translate, std::string* error) {
  auto fail = [error](const char* why) {
    if (error) {
      *error = why;
    }
    return std::nullopt;
  };
  if (fb.format != kFormat8888 && fb.format != kFormat2101010) {
    return fail("unsupported frontbuffer format");
  }
  if (fb.width == 0 || fb.height == 0 || fb.width > 4096 || fb.height > 4096 ||
      fb.pitch < fb.width) {
    return fail("implausible frontbuffer size");
  }
  const uint32_t rows = fb.tiled ? (fb.height + 31) & ~31u : fb.height;
  const uint32_t bytes = fb.pitch * rows * 4;
  const uint8_t* texels = nullptr;
  // The game puts a guest view address in the fetch (0xFECFB000, in the 0xE0000000 view); the GPU
  // masks it to physical. Try it as given, then the physical address in the other views.
  const uint32_t physical = fb.base & 0x1FFFFFFFu;
  const uint32_t candidates[] = {
      fb.base >= 0xA0000000u ? fb.base : 0u,
      0xA0000000u + physical,
      physical >= 0x1000 ? 0xE0000000u + physical - 0x1000 : 0u,
  };
  for (uint32_t address : candidates) {
    if (address && translate(address) && translate(address + bytes - 1)) {
      texels = translate(address);
      break;
    }
  }
  if (!texels) {
    return fail("frontbuffer not mapped");
  }
  Frame frame{fb.width, fb.height, fb.format, fb.tiled, {}};
  frame.rgb.resize(static_cast<size_t>(fb.width) * fb.height * 3);
  for (uint32_t y = 0; y < fb.height; ++y) {
    for (uint32_t x = 0; x < fb.width; ++x) {
      const uint32_t offset = fb.tiled ? TiledOffset(x, y, fb.pitch) : (y * fb.pitch + x) * 4;
      TexelToRgb(texels + offset, fb.format, fb.endian, fb.swizzle,
                 &frame.rgb[(static_cast<size_t>(y) * fb.width + x) * 3]);
    }
  }
  return frame;
}

namespace {

uint32_t Crc32(const uint8_t* data, size_t size, uint32_t crc = 0) {
  static const auto table = [] {
    std::array<uint32_t, 256> t{};
    for (uint32_t n = 0; n < 256; ++n) {
      uint32_t c = n;
      for (int k = 0; k < 8; ++k) {
        c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      }
      t[n] = c;
    }
    return t;
  }();
  crc = ~crc;
  for (size_t i = 0; i < size; ++i) {
    crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
  }
  return ~crc;
}

void Put32(std::vector<uint8_t>& out, uint32_t v) {
  out.push_back(static_cast<uint8_t>(v >> 24));
  out.push_back(static_cast<uint8_t>(v >> 16));
  out.push_back(static_cast<uint8_t>(v >> 8));
  out.push_back(static_cast<uint8_t>(v));
}

void Chunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data) {
  Put32(out, static_cast<uint32_t>(data.size()));
  const size_t start = out.size();
  out.insert(out.end(), type, type + 4);
  out.insert(out.end(), data.begin(), data.end());
  Put32(out, Crc32(out.data() + start, out.size() - start));
}

}  // namespace

std::vector<uint8_t> EncodePng(const Frame& frame) {
  std::vector<uint8_t> raw;
  raw.reserve((static_cast<size_t>(frame.width) * 3 + 1) * frame.height);
  for (uint32_t y = 0; y < frame.height; ++y) {
    raw.push_back(0);  // filter: none
    const auto row = frame.rgb.begin() + static_cast<ptrdiff_t>(y) * frame.width * 3;
    raw.insert(raw.end(), row, row + static_cast<ptrdiff_t>(frame.width) * 3);
  }
  // zlib stream of stored blocks.
  std::vector<uint8_t> z = {0x78, 0x01};
  for (size_t pos = 0; pos < raw.size() || raw.empty();) {
    const size_t n = std::min<size_t>(65535, raw.size() - pos);
    const bool last = pos + n == raw.size();
    z.push_back(last ? 1 : 0);
    z.push_back(static_cast<uint8_t>(n));
    z.push_back(static_cast<uint8_t>(n >> 8));
    z.push_back(static_cast<uint8_t>(~n));
    z.push_back(static_cast<uint8_t>(~n >> 8));
    z.insert(z.end(), raw.begin() + static_cast<ptrdiff_t>(pos),
             raw.begin() + static_cast<ptrdiff_t>(pos + n));
    pos += n;
    if (last) break;
  }
  uint32_t a = 1, b = 0;
  for (uint8_t byte : raw) {
    a = (a + byte) % 65521;
    b = (b + a) % 65521;
  }
  Put32(z, (b << 16) | a);

  std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  std::vector<uint8_t> ihdr;
  Put32(ihdr, frame.width);
  Put32(ihdr, frame.height);
  ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});  // 8 bit, RGB, deflate, no filter set, no interlace
  Chunk(png, "IHDR", ihdr);
  Chunk(png, "IDAT", z);
  Chunk(png, "IEND", {});
  return png;
}

bool WritePng(const std::filesystem::path& path, const Frame& frame) {
  const std::vector<uint8_t> png = EncodePng(frame);
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
  return static_cast<bool>(out);
}

}  // namespace eatlead::capture
