// eatlead - keyboard and mouse button prompts: drawing and encoding the replacement sheet.
// See eatlead_glyph_sheet.h.

#include "eatlead_glyph_sheet.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <utility>

// The SDK's ImGui ships stb_truetype; a private (static) copy here rasterises the key labels.
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wcast-qual"
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "imstb_truetype.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace eatlead::glyphs {

// ---------------------------------------------------------------------------------------------
// Texture layout.

uint32_t TiledOffset(int x, int y, int pitch) {
  // Xenos 2D tiling for 4-byte texels (log2 bpp = 2), as XGAddress2DTiledOffset.
  constexpr int kLog2Bpp = 2;
  const int macro_y = ((y >> 5) * (pitch >> 5)) << (kLog2Bpp + 7);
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

namespace {

// Texel bytes in guest memory: A, B, G, R (k_8_8_8_8 fetched with an 8in32 swap).
void ReadTexel(const uint8_t* p, uint8_t* rgba) {
  rgba[0] = p[3];
  rgba[1] = p[2];
  rgba[2] = p[1];
  rgba[3] = p[0];
}
void WriteTexel(const uint8_t* rgba, uint8_t* p) {
  p[0] = rgba[3];
  p[1] = rgba[2];
  p[2] = rgba[1];
  p[3] = rgba[0];
}

Image DecodeLevel(std::span<const uint8_t> level, int size) {
  Image image{size, size, std::vector<uint8_t>(static_cast<size_t>(size) * size * 4)};
  const int pitch = std::max(size, 32);
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const uint32_t offset = TiledOffset(x, y, pitch);
      if (offset + 4 <= level.size()) {
        ReadTexel(level.data() + offset, &image.rgba[(static_cast<size_t>(y) * size + x) * 4]);
      }
    }
  }
  return image;
}

void EncodeLevel(const Image& image, std::span<uint8_t> level) {
  const int pitch = std::max(image.width, 32);
  for (int y = 0; y < image.height; ++y) {
    for (int x = 0; x < image.width; ++x) {
      const uint32_t offset = TiledOffset(x, y, pitch);
      if (offset + 4 <= level.size()) {
        WriteTexel(&image.rgba[(static_cast<size_t>(y) * image.width + x) * 4],
                   level.data() + offset);
      }
    }
  }
}

// 2x2 box filter on premultiplied colour, so transparent texels do not darken the edges.
Image HalfSize(const Image& in) {
  const int w = in.width / 2;
  const int h = in.height / 2;
  Image out{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h * 4)};
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      float sum[4] = {};
      for (int dy = 0; dy < 2; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
          const uint8_t* p = &in.rgba[((static_cast<size_t>(y) * 2 + dy) * in.width + x * 2 + dx) * 4];
          const float a = p[3] / 255.0f;
          sum[0] += p[0] * a;
          sum[1] += p[1] * a;
          sum[2] += p[2] * a;
          sum[3] += a;
        }
      }
      uint8_t* q = &out.rgba[(static_cast<size_t>(y) * w + x) * 4];
      const float a = sum[3] / 4.0f;
      for (int c = 0; c < 3; ++c) {
        q[c] = static_cast<uint8_t>(
            std::clamp(sum[3] > 0.0f ? sum[c] / sum[3] : 0.0f, 0.0f, 255.0f) + 0.5f);
      }
      q[3] = static_cast<uint8_t>(std::clamp(a * 255.0f + 0.5f, 0.0f, 255.0f));
    }
  }
  return out;
}

}  // namespace

Image DecodeBaseLevel(std::span<const uint8_t> texture) {
  return DecodeLevel(texture.first(std::min<size_t>(texture.size(), kBaseLevelBytes)), kSheetSize);
}

std::vector<uint8_t> EncodeHiResTexture(const Image& sheet) {
  std::vector<uint8_t> out(kHiResTextureBytes, 0);
  EncodeLevel(sheet, std::span<uint8_t>(out).first(kHiResBaseBytes));
  Image level = sheet;
  for (size_t i = 0; i < std::size(kHiResMipOffsets); ++i) {
    level = HalfSize(level);
    const uint32_t start = kHiResBaseBytes + kHiResMipOffsets[i];
    const uint32_t end = kHiResBaseBytes + (i + 1 < std::size(kHiResMipOffsets)
                                                ? kHiResMipOffsets[i + 1]
                                                : kHiResMipBytes);
    EncodeLevel(level, std::span<uint8_t>(out).subspan(start, end - start));
  }
  return out;
}

Image DecodeHiResBaseLevel(std::span<const uint8_t> texture) {
  return DecodeLevel(texture.first(std::min<size_t>(texture.size(), kHiResBaseBytes)), kHiResSize);
}

// xe_gpu_texture_fetch_t (rex/xenos/fetch.h): dword 0 type bits 0-1, pitch / 32 at bit 22, tiled
// bit 31; dword 1 format bits 0-5, base address >> 12 at bit 12; dword 2 width - 1 and height - 1,
// 13 bits each; dword 4 mip_max_level bits 6-9; dword 5 packed_mips bit 11, mip address >> 12 at
// bit 12.
bool IsGameSheetFetch(const FetchWords& w) {
  return (w[0] & 3) == 2 && (w[0] >> 31) == 1 && (w[1] & 0x3F) == 6 &&
         (w[1] & 0xFFFFF000u) != 0 && (w[2] & 0x1FFF) == kSheetSize - 1 &&
         ((w[2] >> 13) & 0x1FFF) == kSheetSize - 1;
}

FetchWords HiResFetch(const FetchWords& game, uint32_t base) {
  FetchWords w = game;
  w[0] = (w[0] & ~(0x1FFu << 22)) | (static_cast<uint32_t>(kHiResSize >> 5) << 22);
  w[1] = (w[1] & 0xFFFu) | (base & 0xFFFFF000u);
  w[2] = (w[2] & ~0x3FFFFFFu) | (kHiResSize - 1) | ((kHiResSize - 1) << 13);
  w[4] = (w[4] & ~(0xFu << 6)) | (kHiResMaxLevel << 6);
  w[5] = (w[5] & 0x7FFu) | ((base + kHiResBaseBytes) & 0xFFFFF000u);  // packed_mips (bit 11) off
  return w;
}

Header ClassifyHeader(const FetchWords& current, const FetchWords& game, const FetchWords& ours) {
  if (current == game && IsGameSheetFetch(game)) {
    return Header::kGame;
  }
  if (current == ours && ours != FetchWords{}) {
    return Header::kOurs;
  }
  return Header::kOther;
}

// ---------------------------------------------------------------------------------------------
// Labels.

std::string KeyLabel(std::string_view name) {
  static constexpr std::pair<std::string_view, std::string_view> kNames[] = {
      {"Space", "SPACE"},     {"Return", "ENTER"},   {"Escape", "ESC"},
      {"Backspace", "BKSP"},  {"Tab", "TAB"},        {"Shift", "SHIFT"},
      {"Control", "CTRL"},    {"Alt", "ALT"},        {"Delete", "DEL"},
      {"Insert", "INS"},      {"Home", "HOME"},      {"End", "END"},
      {"PageUp", "PGUP"},     {"PageDown", "PGDN"},  {"CapsLock", "CAPS"},
      {"Up", "UP"},           {"Down", "DOWN"},      {"Left", "LEFT"},
      {"Right", "RIGHT"},     {"Mouse4", "M4"},      {"Mouse5", "M5"},
      {"Backtick", "`"},      {"Minus", "-"},        {"Plus", "="},
      {"Comma", ","},         {"Period", "."},       {"Semicolon", ";"},
      {"Slash", "/"},         {"Backslash", "\\"},   {"LBracket", "["},
      {"RBracket", "]"},      {"Quote", "'"},        {"NumpadEnter", "ENTER"},
      {"NumpadPlus", "+"},    {"NumpadMinus", "-"},  {"NumpadStar", "*"},
      {"NumpadSlash", "/"},
  };
  for (const auto& [key, label] : kNames) {
    if (name == key) {
      return std::string(label);
    }
  }
  if (name.starts_with("Numpad") && name.size() == 7) {
    return std::string("NUM") + name.back();
  }
  std::string out(name);
  for (char& c : out) {
    if (c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - 'a' + 'A');
    }
  }
  return out;
}

// ---------------------------------------------------------------------------------------------
// Fonts.

struct Font::Impl {
  std::vector<uint8_t> data;
  stbtt_fontinfo info{};
  float cap_units = 0.0f;  // height of 'H' in font units
};

Font::Font(std::vector<uint8_t> ttf) {
  auto impl = new Impl{std::move(ttf)};
  const int offset = stbtt_GetFontOffsetForIndex(impl->data.data(), 0);
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  if (offset < 0 || !stbtt_InitFont(&impl->info, impl->data.data(), offset) ||
      !stbtt_GetCodepointBox(&impl->info, 'H', &x0, &y0, &x1, &y1) || y1 <= y0) {
    delete impl;
    return;
  }
  impl->cap_units = static_cast<float>(y1 - y0);
  impl_ = impl;
}

Font::~Font() {
  delete impl_;
}
Font::Font(Font&& other) noexcept : impl_(std::exchange(other.impl_, nullptr)) {}
Font& Font::operator=(Font&& other) noexcept {
  if (this != &other) {
    delete impl_;
    impl_ = std::exchange(other.impl_, nullptr);
  }
  return *this;
}

namespace {

// The fallback: a 5x7 pixel font of our own for when no system font loads.
struct PixelGlyph {
  char c;
  const char* rows[7];
};
constexpr PixelGlyph kPixelFont[] = {
    {'A', {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'B', {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."}},
    {'C', {".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."}},
    {'D', {"####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."}},
    {'E', {"#####", "#....", "#....", "####.", "#....", "#....", "#####"}},
    {'F', {"#####", "#....", "#....", "####.", "#....", "#....", "#...."}},
    {'G', {".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".####"}},
    {'H', {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'I', {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "#####"}},
    {'J', {"..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."}},
    {'K', {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"}},
    {'L', {"#....", "#....", "#....", "#....", "#....", "#....", "#####"}},
    {'M', {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"}},
    {'N', {"#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#", "#...#"}},
    {'O', {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'P', {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."}},
    {'Q', {".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"}},
    {'R', {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"}},
    {'S', {".####", "#....", "#....", ".###.", "....#", "....#", "####."}},
    {'T', {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}},
    {'U', {"#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'V', {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."}},
    {'W', {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"}},
    {'X', {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"}},
    {'Y', {"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."}},
    {'Z', {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"}},
    {'0', {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."}},
    {'1', {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."}},
    {'2', {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"}},
    {'3', {"#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."}},
    {'4', {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."}},
    {'5', {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."}},
    {'6', {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."}},
    {'7', {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."}},
    {'8', {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."}},
    {'9', {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."}},
    {'-', {".....", ".....", ".....", "#####", ".....", ".....", "....."}},
    {'=', {".....", ".....", "#####", ".....", "#####", ".....", "....."}},
    {'+', {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."}},
    {'/', {"....#", "....#", "...#.", "..#..", ".#...", "#....", "#...."}},
    {'*', {".....", "#.#.#", ".###.", "#####", ".###.", "#.#.#", "....."}},
    {'.', {".....", ".....", ".....", ".....", ".....", ".##..", ".##.."}},
    {',', {".....", ".....", ".....", ".....", ".##..", "..#..", ".#..."}},
    {';', {".....", ".##..", ".##..", ".....", ".##..", "..#..", ".#..."}},
    {'[', {".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###."}},
    {']', {".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###."}},
    {'\\', {"#....", "#....", ".#...", "..#..", "...#.", "....#", "....#"}},
    {'\'', {"..#..", "..#..", ".#...", ".....", ".....", ".....", "....."}},
    {'`', {".#...", "..#..", ".....", ".....", ".....", ".....", "....."}},
};

const PixelGlyph* FindPixelGlyph(char c) {
  for (const PixelGlyph& g : kPixelFont) {
    if (g.c == c) {
      return &g;
    }
  }
  return nullptr;
}

Image RenderPixelText(std::string_view text, float cap_px) {
  const float cell = std::max(cap_px / 7.0f, 0.5f);
  const int columns = static_cast<int>(text.size()) * 6 - 1;
  Image out{std::max(1, static_cast<int>(std::ceil(columns * cell))),
            std::max(1, static_cast<int>(std::ceil(7 * cell))), {}};
  out.rgba.assign(static_cast<size_t>(out.width) * out.height * 4, 0);
  constexpr int kSamples = 4;
  for (int y = 0; y < out.height; ++y) {
    for (int x = 0; x < out.width; ++x) {
      int hits = 0;
      for (int sy = 0; sy < kSamples; ++sy) {
        for (int sx = 0; sx < kSamples; ++sx) {
          const float fx = (x + (sx + 0.5f) / kSamples) / cell;
          const float fy = (y + (sy + 0.5f) / kSamples) / cell;
          const int col = static_cast<int>(fx);
          const int row = static_cast<int>(fy);
          const int index = col / 6;
          const int gx = col % 6;
          if (row < 0 || row >= 7 || gx >= 5 || index >= static_cast<int>(text.size())) {
            continue;
          }
          const PixelGlyph* g = FindPixelGlyph(text[index]);
          if (g && g->rows[row][gx] == '#') {
            ++hits;
          }
        }
      }
      out.rgba[(static_cast<size_t>(y) * out.width + x) * 4 + 3] =
          static_cast<uint8_t>(hits * 255 / (kSamples * kSamples));
    }
  }
  return out;
}

}  // namespace

Image Font::Render(std::string_view text, float cap_px) const {
  if (!impl_) {
    return RenderPixelText(text, cap_px);
  }
  const float scale = cap_px / impl_->cap_units;
  int ascent = 0, descent = 0, gap = 0;
  stbtt_GetFontVMetrics(&impl_->info, &ascent, &descent, &gap);
  const int baseline = static_cast<int>(std::ceil(ascent * scale));
  const int height = baseline + static_cast<int>(std::ceil(-descent * scale)) + 2;
  float pen = 1.0f;
  int prev = 0;
  for (char c : text) {
    int advance = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&impl_->info, static_cast<unsigned char>(c), &advance, &lsb);
    if (prev) {
      pen += stbtt_GetCodepointKernAdvance(&impl_->info, prev, static_cast<unsigned char>(c)) * scale;
    }
    pen += advance * scale;
    prev = static_cast<unsigned char>(c);
  }
  Image out{static_cast<int>(std::ceil(pen)) + 2, height, {}};
  out.rgba.assign(static_cast<size_t>(out.width) * out.height * 4, 0);
  pen = 1.0f;
  prev = 0;
  for (char c : text) {
    const int cp = static_cast<unsigned char>(c);
    if (prev) {
      pen += stbtt_GetCodepointKernAdvance(&impl_->info, prev, cp) * scale;
    }
    int advance = 0, lsb = 0;
    stbtt_GetCodepointHMetrics(&impl_->info, cp, &advance, &lsb);
    const float shift = pen - std::floor(pen);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetCodepointBitmapBoxSubpixel(&impl_->info, cp, scale, scale, shift, 0.0f, &x0, &y0,
                                        &x1, &y1);
    const int gw = x1 - x0;
    const int gh = y1 - y0;
    if (gw > 0 && gh > 0) {
      std::vector<uint8_t> bitmap(static_cast<size_t>(gw) * gh);
      stbtt_MakeCodepointBitmapSubpixel(&impl_->info, bitmap.data(), gw, gh, gw, scale, scale,
                                        shift, 0.0f, cp);
      const int ox = static_cast<int>(std::floor(pen)) + x0;
      const int oy = baseline + y0;
      for (int y = 0; y < gh; ++y) {
        for (int x = 0; x < gw; ++x) {
          const int tx = ox + x;
          const int ty = oy + y;
          if (tx < 0 || ty < 0 || tx >= out.width || ty >= out.height) {
            continue;
          }
          uint8_t& a = out.rgba[(static_cast<size_t>(ty) * out.width + tx) * 4 + 3];
          a = static_cast<uint8_t>(std::min(255, a + bitmap[static_cast<size_t>(y) * gw + x]));
        }
      }
    }
    pen += advance * scale;
    prev = cp;
  }
  return out;
}

// ---------------------------------------------------------------------------------------------
// Drawing.

namespace {

struct Color {
  float r, g, b, a;
};
Color Mix(Color a, Color b, float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t,
          a.a + (b.a - a.a) * t};
}
constexpr Color Rgb(int r, int g, int b, float a = 1.0f) {
  return {r / 255.0f, g / 255.0f, b / 255.0f, a};
}

// Palette, picked to sit next to the game's light LB / RB caps.
constexpr Color kOutline = Rgb(24, 26, 32);
constexpr Color kSkirtTop = Rgb(150, 153, 162);
constexpr Color kSkirtBottom = Rgb(96, 99, 108);
constexpr Color kFaceTop = Rgb(252, 252, 252);
constexpr Color kFaceBottom = Rgb(200, 203, 212);
constexpr Color kInk = Rgb(34, 38, 56);
constexpr Color kAccentTop = Rgb(255, 205, 80);
constexpr Color kAccentBottom = Rgb(236, 140, 20);

// A float RGBA canvas (premultiplied) for one sprite, shapes antialiased by 4x4 supersampling.
class Canvas {
 public:
  Canvas(int w, int h) : w_(w), h_(h), px_(static_cast<size_t>(w) * h * 4, 0.0f) {}

  using Inside = std::function<bool(float, float)>;
  using Shade = std::function<Color(float, float)>;

  void Fill(const Inside& inside, const Shade& shade) {
    constexpr int kSamples = 4;
    for (int y = 0; y < h_; ++y) {
      for (int x = 0; x < w_; ++x) {
        int hits = 0;
        for (int sy = 0; sy < kSamples; ++sy) {
          for (int sx = 0; sx < kSamples; ++sx) {
            if (inside(x + (sx + 0.5f) / kSamples, y + (sy + 0.5f) / kSamples)) {
              ++hits;
            }
          }
        }
        if (hits == 0) {
          continue;
        }
        const Color c = shade(x + 0.5f, y + 0.5f);
        Over(x, y, c, c.a * hits / float(kSamples * kSamples));
      }
    }
  }

  // An alpha image (text) centred on (cx, cy), tinted.
  void Stamp(const Image& alpha, float cx, float cy, Color tint) {
    // Centre on the ink, not the image box.
    int ix0 = alpha.width, iy0 = alpha.height, ix1 = -1, iy1 = -1;
    for (int y = 0; y < alpha.height; ++y) {
      for (int x = 0; x < alpha.width; ++x) {
        if (alpha.rgba[(static_cast<size_t>(y) * alpha.width + x) * 4 + 3]) {
          ix0 = std::min(ix0, x);
          iy0 = std::min(iy0, y);
          ix1 = std::max(ix1, x);
          iy1 = std::max(iy1, y);
        }
      }
    }
    if (ix1 < 0) {
      return;
    }
    const int ox = static_cast<int>(std::lround(cx - (ix0 + ix1 + 1) / 2.0f));
    const int oy = static_cast<int>(std::lround(cy - (iy0 + iy1 + 1) / 2.0f));
    for (int y = iy0; y <= iy1; ++y) {
      for (int x = ix0; x <= ix1; ++x) {
        const float a = alpha.rgba[(static_cast<size_t>(y) * alpha.width + x) * 4 + 3] / 255.0f;
        if (a > 0.0f) {
          Over(ox + x, oy + y, tint, tint.a * a);
        }
      }
    }
  }

  void CopyTo(Image& sheet, int x0, int y0) const {
    for (int y = 0; y < h_; ++y) {
      for (int x = 0; x < w_; ++x) {
        const float* p = &px_[(static_cast<size_t>(y) * w_ + x) * 4];
        uint8_t* q = &sheet.rgba[(static_cast<size_t>(y0 + y) * sheet.width + x0 + x) * 4];
        const float a = p[3];
        for (int c = 0; c < 3; ++c) {
          q[c] = static_cast<uint8_t>(
              std::clamp(a > 0.0f ? p[c] / a : 0.0f, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
        q[3] = static_cast<uint8_t>(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f);
      }
    }
  }

  int Width() const { return w_; }
  int Height() const { return h_; }

 private:
  void Over(int x, int y, Color c, float a) {
    if (x < 0 || y < 0 || x >= w_ || y >= h_ || a <= 0.0f) {
      return;
    }
    float* p = &px_[(static_cast<size_t>(y) * w_ + x) * 4];
    p[0] = c.r * a + p[0] * (1.0f - a);
    p[1] = c.g * a + p[1] * (1.0f - a);
    p[2] = c.b * a + p[2] * (1.0f - a);
    p[3] = a + p[3] * (1.0f - a);
  }

  int w_, h_;
  std::vector<float> px_;
};

struct Box {
  float x0, y0, x1, y1;
  float W() const { return x1 - x0; }
  float H() const { return y1 - y0; }
  Box Inset(float l, float t, float r, float b) const { return {x0 + l, y0 + t, x1 - r, y1 - b}; }
};

Canvas::Inside RoundRect(Box b, float radius) {
  radius = std::min({radius, b.W() / 2, b.H() / 2});
  return [b, radius](float x, float y) {
    if (x < b.x0 || x > b.x1 || y < b.y0 || y > b.y1) {
      return false;
    }
    const float cx = std::clamp(x, b.x0 + radius, b.x1 - radius);
    const float cy = std::clamp(y, b.y0 + radius, b.y1 - radius);
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= radius * radius;
  };
}

Canvas::Inside Triangle(float ax, float ay, float bx, float by, float cx, float cy) {
  return [=](float x, float y) {
    auto side = [](float x0, float y0, float x1, float y1, float px, float py) {
      return (x1 - x0) * (py - y0) - (y1 - y0) * (px - x0);
    };
    const float d0 = side(ax, ay, bx, by, x, y);
    const float d1 = side(bx, by, cx, cy, x, y);
    const float d2 = side(cx, cy, ax, ay, x, y);
    return (d0 >= 0 && d1 >= 0 && d2 >= 0) || (d0 <= 0 && d1 <= 0 && d2 <= 0);
  };
}

Canvas::Shade Vertical(Box b, Color top, Color bottom) {
  return [=](float, float y) { return Mix(top, bottom, (y - b.y0) / std::max(1.0f, b.H())); };
}

// An arrow pointing in a direction, filling `b`.
void Arrow(Canvas& canvas, Box b, std::string_view direction, Color color) {
  const float cx = (b.x0 + b.x1) / 2;
  const float cy = (b.y0 + b.y1) / 2;
  const float r = std::min(b.W(), b.H()) / 2;
  Canvas::Inside shape;
  if (direction == "UP") {
    shape = Triangle(cx, cy - r, cx + r, cy + r * 0.7f, cx - r, cy + r * 0.7f);
  } else if (direction == "DOWN") {
    shape = Triangle(cx, cy + r, cx - r, cy - r * 0.7f, cx + r, cy - r * 0.7f);
  } else if (direction == "LEFT") {
    shape = Triangle(cx - r, cy, cx + r * 0.7f, cy - r, cx + r * 0.7f, cy + r);
  } else {
    shape = Triangle(cx + r, cy, cx - r * 0.7f, cy + r, cx - r * 0.7f, cy - r);
  }
  canvas.Fill(shape, [color](float, float) { return color; });
}

bool IsArrowLabel(std::string_view label) {
  return label == "UP" || label == "DOWN" || label == "LEFT" || label == "RIGHT";
}

// A keyboard key: dark outline, a skirt that shows the key's depth at the bottom, a light face
// with a soft top gloss, and the label in dark ink.
// `u` is the size of one pixel of the game's 256 sheet (2 at 2x), for strokes and gaps.
void Keycap(Canvas& canvas, Box b, std::string_view label, const Font& font, float u) {
  const float radius = std::min(b.W(), b.H()) * 0.22f;
  const float depth = std::max(2.0f * u, b.H() * 0.12f);
  canvas.Fill(RoundRect(b, radius), [](float, float) { return kOutline; });
  const Box skirt = b.Inset(1.2f * u, 1.2f * u, 1.2f * u, 1.2f * u);
  canvas.Fill(RoundRect(skirt, radius - 1.0f * u), Vertical(skirt, kSkirtTop, kSkirtBottom));
  const Box face = skirt.Inset(1.6f * u, 1.0f * u, 1.6f * u, depth);
  canvas.Fill(RoundRect(face, radius - 1.5f * u), Vertical(face, kFaceTop, kFaceBottom));
  const Box gloss = face.Inset(1.0f * u, 0.5f * u, 1.0f * u, face.H() * 0.55f);
  canvas.Fill(RoundRect(gloss, radius - 2.0f * u), [gloss](float, float y) {
    return Color{1.0f, 1.0f, 1.0f, 0.45f * (1.0f - (y - gloss.y0) / std::max(1.0f, gloss.H()))};
  });

  if (label.empty()) {
    return;
  }
  const float cx = (face.x0 + face.x1) / 2;
  const float cy = (face.y0 + face.y1) / 2;
  if (IsArrowLabel(label)) {
    const float s = std::min(face.W(), face.H()) * 0.5f;
    Arrow(canvas, {cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2}, label, kInk);
    return;
  }
  // As big as fits: up to 55% of the face height for one character, less for words.
  float cap = face.H() * (label.size() == 1 ? 0.55f : 0.42f);
  const float max_width = face.W() - 3.0f * u;
  Image text = font.Render(label, cap);
  for (int i = 0; i < 12 && text.width - 2 > max_width && cap > 4.0f * u; ++i) {
    cap *= std::max(0.5f, max_width / (text.width - 2)) * 0.98f;
    text = font.Render(label, cap);
  }
  canvas.Stamp(text, cx, cy, kInk);
}

// A mouse seen from above: pill body, two buttons split by a line, the wheel between them.
// `lit`: 0 left, 1 right, 2 middle (wheel), -1 none.
void MouseIcon(Canvas& canvas, Box b, int lit, int wheel_sign, float u) {
  const float h = b.H();
  const float w = std::min(b.W(), h * 0.66f);
  const float cx = (b.x0 + b.x1) / 2;
  const Box body{cx - w / 2, b.y0, cx + w / 2, b.y1};
  const float radius = w * 0.48f;
  canvas.Fill(RoundRect(body, radius), [](float, float) { return kOutline; });
  const Box shell = body.Inset(1.3f * u, 1.3f * u, 1.3f * u, 1.3f * u);
  canvas.Fill(RoundRect(shell, radius - 1.3f * u), Vertical(shell, kFaceTop, kFaceBottom));
  const float split_y = shell.y0 + shell.H() * 0.44f;
  // Lit button: the left or right half above the split, inside the shell.
  if (lit == 0 || lit == 1) {
    const auto shell_inside = RoundRect(shell, radius - 1.3f * u);
    const float mid = cx;
    canvas.Fill(
        [=](float x, float y) {
          return shell_inside(x, y) && y < split_y && (lit == 0 ? x < mid : x > mid);
        },
        Vertical(shell, kAccentTop, kAccentBottom));
  }
  // Seams.
  canvas.Fill(
      [=](float x, float y) {
        return y > shell.y0 && y < split_y && std::fabs(x - cx) < 0.6f * u;
      },
      [](float, float) { return kOutline; });
  canvas.Fill(
      [=](float x, float y) {
        return std::fabs(y - split_y) < 0.6f * u && x > shell.x0 + 0.5f * u &&
               x < shell.x1 - 0.5f * u;
      },
      [](float, float) { return kOutline; });
  // Wheel.
  const float ww = std::max(3.0f * u, w * 0.2f);
  const Box wheel{cx - ww / 2, shell.y0 + shell.H() * 0.12f, cx + ww / 2,
                  shell.y0 + shell.H() * 0.36f};
  canvas.Fill(RoundRect(wheel, ww / 2), [](float, float) { return kOutline; });
  if (lit == 2 || wheel_sign != 0) {
    canvas.Fill(RoundRect(wheel.Inset(0.8f * u, 0.8f * u, 0.8f * u, 0.8f * u), ww / 2 - 0.8f * u),
                Vertical(wheel, kAccentTop, kAccentBottom));
  }
  if (wheel_sign != 0) {
    // An arrow beside the mouse showing the wheel direction.
    const float s = std::min((b.x1 - body.x1) - 1.0f * u, h * 0.3f);
    if (s >= 4.0f * u) {
      const float ax = body.x1 + 1.0f * u + s / 2;
      const float ay = (wheel.y0 + wheel.y1) / 2;
      Arrow(canvas, {ax - s / 2, ay - s / 2, ax + s / 2, ay + s / 2},
            wheel_sign > 0 ? "UP" : "DOWN", kOutline);
    }
  }
}

void DrawGlyph(Canvas& canvas, const Glyph& glyph, const Font& font, float u) {
  const Box all{0.5f * u, 0.5f * u, canvas.Width() - 0.5f * u, canvas.Height() - 0.5f * u};
  switch (glyph.kind) {
    case Glyph::Kind::kKeep:
      return;
    case Glyph::Kind::kKey: {
      // Keys stay key-shaped: no wider than 1.25x their height unless the label needs it.
      Box b = all;
      const float max_w = std::max(b.H() * 1.25f, glyph.labels[0].size() > 2 ? b.W() : 0.0f);
      if (b.W() > max_w) {
        const float cx = (b.x0 + b.x1) / 2;
        b.x0 = cx - max_w / 2;
        b.x1 = cx + max_w / 2;
      }
      Keycap(canvas, b, glyph.labels[0], font, u);
      return;
    }
    case Glyph::Kind::kMouse:
      MouseIcon(canvas, all.Inset(0, u, 0, u), glyph.mouse_button, 0, u);
      return;
    case Glyph::Kind::kWheel:
      MouseIcon(canvas, all.Inset(0, u, 0, u), 2, glyph.wheel_sign, u);
      return;
    case Glyph::Kind::kTwoKeys: {
      const float gap = 2.0f * u;
      const float kw = (all.W() - gap) / 2;
      const float kh = std::min(all.H(), kw * 1.15f);
      const float y0 = all.y0 + (all.H() - kh) / 2;
      Keycap(canvas, {all.x0, y0, all.x0 + kw, y0 + kh}, glyph.labels[0], font, u);
      Keycap(canvas, {all.x1 - kw, y0, all.x1, y0 + kh}, glyph.labels[1], font, u);
      return;
    }
    case Glyph::Kind::kMoveKeys: {
      // Single-letter keys read best as one wide cap ("WASD"); a cluster of four tiny caps
      // only for longer names.
      if (std::all_of(glyph.labels.begin(), glyph.labels.end(),
                      [](const std::string& l) { return l.size() == 1; })) {
        const std::string word = glyph.labels[0] + glyph.labels[1] + glyph.labels[2] +
                                 glyph.labels[3];
        const float h = std::min(all.H(), all.W() * 0.62f);
        const float y0 = all.y0 + (all.H() - h) / 2;
        Keycap(canvas, {all.x0, y0, all.x1, y0 + h}, word, font, u);
        return;
      }
      // W on top, A S D below.
      const float gap = 1.0f * u;
      const float s = std::min((all.W() - 2 * gap) / 3, (all.H() - gap) / 2);
      const float x0 = all.x0 + (all.W() - (3 * s + 2 * gap)) / 2;
      const float y0 = all.y0 + (all.H() - (2 * s + gap)) / 2;
      Keycap(canvas, {x0 + s + gap, y0, x0 + 2 * s + gap, y0 + s}, glyph.labels[0], font, u);
      for (int i = 0; i < 3; ++i) {
        const float x = x0 + i * (s + gap);
        Keycap(canvas, {x, y0 + s + gap, x + s, y0 + 2 * s + gap}, glyph.labels[i + 1], font, u);
      }
      return;
    }
    case Glyph::Kind::kMouseMove: {
      // The mouse with arrows to the four sides: aim.
      const float s = std::max(4.0f * u, all.H() * 0.16f);
      const Box mouse = all.Inset(s + 1.5f * u, s + 0.5f * u, s + 1.5f * u, s + 0.5f * u);
      MouseIcon(canvas, mouse, -1, 0, u);
      const float cx = (all.x0 + all.x1) / 2;
      const float cy = (all.y0 + all.y1) / 2;
      const float mw = std::min(mouse.W(), mouse.H() * 0.66f);
      Arrow(canvas, {cx - s / 2, all.y0, cx + s / 2, all.y0 + s}, "UP", kOutline);
      Arrow(canvas, {cx - s / 2, all.y1 - s, cx + s / 2, all.y1}, "DOWN", kOutline);
      Arrow(canvas, {cx - mw / 2 - s - u, cy - s / 2, cx - mw / 2 - u, cy + s / 2}, "LEFT",
            kOutline);
      Arrow(canvas, {cx + mw / 2 + u, cy - s / 2, cx + mw / 2 + s + u, cy + s / 2}, "RIGHT",
            kOutline);
      return;
    }
  }
}

}  // namespace

namespace {

// Bilinear, on premultiplied colour (texel centres line up), for the sprites left as the pad's.
Image ScaleUp(const Image& in, int scale) {
  if (scale == 1) {
    return in;
  }
  const int w = in.width * scale;
  const int h = in.height * scale;
  Image out{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h * 4)};
  auto texel = [&](int x, int y, float* p) {
    x = std::clamp(x, 0, in.width - 1);
    y = std::clamp(y, 0, in.height - 1);
    const uint8_t* t = &in.rgba[(static_cast<size_t>(y) * in.width + x) * 4];
    const float a = t[3] / 255.0f;
    p[0] = t[0] * a;
    p[1] = t[1] * a;
    p[2] = t[2] * a;
    p[3] = a;
  };
  for (int y = 0; y < h; ++y) {
    const float sy = (y + 0.5f) / scale - 0.5f;
    const int y0 = static_cast<int>(std::floor(sy));
    const float fy = sy - y0;
    for (int x = 0; x < w; ++x) {
      const float sx = (x + 0.5f) / scale - 0.5f;
      const int x0 = static_cast<int>(std::floor(sx));
      const float fx = sx - x0;
      float c[4][4];
      texel(x0, y0, c[0]);
      texel(x0 + 1, y0, c[1]);
      texel(x0, y0 + 1, c[2]);
      texel(x0 + 1, y0 + 1, c[3]);
      float v[4];
      for (int k = 0; k < 4; ++k) {
        v[k] = (c[0][k] * (1 - fx) + c[1][k] * fx) * (1 - fy) + (c[2][k] * (1 - fx) + c[3][k] * fx) * fy;
      }
      uint8_t* q = &out.rgba[(static_cast<size_t>(y) * w + x) * 4];
      for (int k = 0; k < 3; ++k) {
        q[k] = static_cast<uint8_t>(std::clamp(v[3] > 0.0f ? v[k] / v[3] : 0.0f, 0.0f, 255.0f) + 0.5f);
      }
      q[3] = static_cast<uint8_t>(std::clamp(v[3], 0.0f, 1.0f) * 255.0f + 0.5f);
    }
  }
  return out;
}

}  // namespace

Image BuildSheet(const Image& original, const GlyphSet& glyphs, const Font& font, int scale) {
  Image sheet = ScaleUp(original, scale);
  for (size_t i = 0; i < glyphs.size(); ++i) {
    const Glyph& glyph = glyphs[i];
    if (glyph.kind == Glyph::Kind::kKeep) {
      continue;
    }
    const Rect& r = kSpriteRects[i];
    const int x0 = r.x0 * scale, y0 = r.y0 * scale, w = r.Width() * scale, h = r.Height() * scale;
    for (int y = y0; y < y0 + h; ++y) {
      std::memset(&sheet.rgba[(static_cast<size_t>(y) * sheet.width + x0) * 4], 0,
                  static_cast<size_t>(w) * 4);
    }
    Canvas canvas(w, h);
    DrawGlyph(canvas, glyph, font, static_cast<float>(scale));
    canvas.CopyTo(sheet, x0, y0);
  }
  return sheet;
}

}  // namespace eatlead::glyphs
