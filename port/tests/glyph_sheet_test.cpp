// Tests for port/src/eatlead_glyph_sheet.{h,cpp}. No SDK and no game data: the "original" sheet is
// synthetic. Run with port/tests/run_unit_tests.sh.
//
//   glyph_sheet_test                      run the tests
//   glyph_sheet_test --font F.ttf         also run them with a TrueType font
//   glyph_sheet_test --preview OUT.tga [--font F.ttf] [--gam PATH]
//       write the keyboard and mouse sheet (512x512) for the default bindings, over the real sheet when the
//       game's .gam is given (read at run time, never stored), for looking at.
// test-sources: eatlead_glyph_sheet.cpp
// test-needs: imgui

#include "eatlead_glyph_sheet.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using namespace eatlead::glyphs;

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  }
}

std::vector<uint8_t> ReadFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), {});
}

Image Synthetic() {
  Image image{kSheetSize, kSheetSize, std::vector<uint8_t>(kSheetSize * kSheetSize * 4)};
  for (int y = 0; y < kSheetSize; ++y) {
    for (int x = 0; x < kSheetSize; ++x) {
      uint8_t* p = &image.rgba[(y * kSheetSize + x) * 4];
      p[0] = static_cast<uint8_t>(x);
      p[1] = static_cast<uint8_t>(y);
      p[2] = static_cast<uint8_t>(x ^ y);
      p[3] = static_cast<uint8_t>((x * 7 + y * 3) & 0xFF);
    }
  }
  return image;
}

// The default bindings as the port draws them (eatlead_kbm.cpp builds this from live bindings).
GlyphSet DefaultGlyphs() {
  GlyphSet g{};
  auto key = [](std::string label) { return Glyph{Glyph::Kind::kKey, {label, "", "", ""}}; };
  g[size_t(Sprite::kA)] = key("SPACE");
  g[size_t(Sprite::kX)] = key("F");
  g[size_t(Sprite::kB)] = key("E");
  g[size_t(Sprite::kY)] = key("Q");
  g[size_t(Sprite::kBack)] = key("BKSP");
  g[size_t(Sprite::kStart)] = key("ESC");
  g[size_t(Sprite::kLStick)] = {Glyph::Kind::kMoveKeys, {"W", "A", "S", "D"}};
  g[size_t(Sprite::kRStick)] = {Glyph::Kind::kMouseMove};
  g[size_t(Sprite::kLB)] = key("SHIFT");
  g[size_t(Sprite::kRB)] = key("R");
  g[size_t(Sprite::kRT)] = {Glyph::Kind::kMouse, {}, 0};
  g[size_t(Sprite::kLT)] = {Glyph::Kind::kMouse, {}, 1};
  g[size_t(Sprite::kDpadRight)] = key("2");
  g[size_t(Sprite::kDpadLeft)] = key("1");
  g[size_t(Sprite::kDpadDown)] = key("4");
  g[size_t(Sprite::kDpadUp)] = key("3");
  g[size_t(Sprite::kL3)] = key("C");
  g[size_t(Sprite::kR3)] = key("TAB");
  g[size_t(Sprite::kDpadLeftRight)] = {Glyph::Kind::kTwoKeys, {"1", "2", "", ""}};
  g[size_t(Sprite::kDpadUpDown)] = {Glyph::Kind::kTwoKeys, {"3", "4", "", ""}};
  return g;
}

void TestTiling() {
  std::set<uint32_t> seen;
  bool in_range = true;
  for (int y = 0; y < 256; ++y) {
    for (int x = 0; x < 256; ++x) {
      const uint32_t o = TiledOffset(x, y, 256);
      in_range = in_range && o + 4 <= kBaseLevelBytes && o % 4 == 0;
      seen.insert(o);
    }
  }
  Check(in_range, "256 level: offsets inside the base level, texel aligned");
  Check(seen.size() == 256u * 256u, "256 level: every texel has its own offset");
  std::set<uint32_t> small;
  for (int y = 0; y < 32; ++y) {
    for (int x = 0; x < 32; ++x) {
      small.insert(TiledOffset(x, y, 32));
    }
  }
  Check(small.size() == 1024 && *small.rbegin() + 4 <= 0x1000, "32 level fits its 4 KB slot");
}

Image Flat(int size, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
  Image image{size, size, std::vector<uint8_t>(static_cast<size_t>(size) * size * 4)};
  for (size_t i = 0; i < image.rgba.size(); i += 4) {
    image.rgba[i] = r;
    image.rgba[i + 1] = g;
    image.rgba[i + 2] = b;
    image.rgba[i + 3] = a;
  }
  return image;
}

void TestHiResTexture() {
  Image image{kHiResSize, kHiResSize, std::vector<uint8_t>(kHiResSize * kHiResSize * 4)};
  for (int y = 0; y < kHiResSize; ++y) {
    for (int x = 0; x < kHiResSize; ++x) {
      uint8_t* p = &image.rgba[(y * kHiResSize + x) * 4];
      p[0] = static_cast<uint8_t>(x);
      p[1] = static_cast<uint8_t>(y);
      p[2] = static_cast<uint8_t>(x ^ y);
      p[3] = static_cast<uint8_t>((x * 7 + y * 3) & 0xFF);
    }
  }
  const std::vector<uint8_t> texture = EncodeHiResTexture(image);
  Check(texture.size() == kHiResTextureBytes, "hi-res: base level and mips");
  Check(DecodeHiResBaseLevel(texture).rgba == image.rgba, "hi-res: base level round trips");
  std::set<uint32_t> seen;
  for (int y = 0; y < kHiResSize; ++y) {
    for (int x = 0; x < kHiResSize; ++x) {
      seen.insert(TiledOffset(x, y, kHiResSize));
    }
  }
  Check(seen.size() == size_t(kHiResSize) * kHiResSize && *seen.rbegin() + 4 <= kHiResBaseBytes,
        "hi-res: 512 tiling fills the base level exactly");
  // Texel bytes A, B, G, R, as the game's sheet (its fetch constant's format, endian and swizzle).
  Image one = Flat(kHiResSize, 0, 0, 0, 0);
  one.rgba[0] = 0x11;
  one.rgba[1] = 0x22;
  one.rgba[2] = 0x33;
  one.rgba[3] = 0x44;
  const std::vector<uint8_t> t1 = EncodeHiResTexture(one);
  const uint32_t o = TiledOffset(0, 0, kHiResSize);
  Check(t1[o] == 0x44 && t1[o + 1] == 0x33 && t1[o + 2] == 0x22 && t1[o + 3] == 0x11,
        "hi-res: texel bytes are A, B, G, R");
  // Every mip down to 32 is filled, at the offsets the fetch constant's mip address implies.
  const std::vector<uint8_t> t2 = EncodeHiResTexture(Flat(kHiResSize, 200, 100, 50, 255));
  for (size_t i = 0; i < std::size(kHiResMipSizes); ++i) {
    const int size = kHiResMipSizes[i];
    const uint32_t m = kHiResBaseBytes + kHiResMipOffsets[i] + TiledOffset(size - 1, size - 1, size);
    Check(m + 4 <= kHiResTextureBytes && t2[m] == 255 && t2[m + 1] == 50 && t2[m + 2] == 100 &&
              t2[m + 3] == 200,
          ("hi-res: mip " + std::to_string(size) + " is written").c_str());
  }
}

// The game's fetch constant for the sheet, as found in memory (asset "ui_x360buttons" + 0x94).
constexpr FetchWords kGameFetch = {0x82000002, 0xF7BBB086, 0x001FE0FF,
                                   0x00000C14, 0x00000200, 0xF7BFBA00};

void TestFetch() {
  Check(IsGameSheetFetch(kGameFetch), "the game's fetch constant is the sheet's");
  FetchWords other_size = kGameFetch;
  other_size[2] = 0x000FE07F;  // 128x128
  Check(!IsGameSheetFetch(other_size), "another size is not the sheet");
  FetchWords narrow = kGameFetch;
  narrow[2] = (narrow[2] & ~0x1FFFu) | 127;  // 128 wide
  Check(!IsGameSheetFetch(narrow), "another width is not the sheet");
  FetchWords short_ = kGameFetch;
  short_[2] = (short_[2] & ~(0x1FFFu << 13)) | (127u << 13);  // 128 high
  Check(!IsGameSheetFetch(short_), "another height is not the sheet");
  FetchWords other_format = kGameFetch;
  other_format[1] = (other_format[1] & ~0x3Fu) | 7;
  Check(!IsGameSheetFetch(other_format), "another format is not the sheet");

  const uint32_t base = 0x01230000;
  const FetchWords ours = HiResFetch(kGameFetch, base);
  Check((ours[1] & 0xFFFFF000u) == base, "ours: base address");
  Check((ours[0] >> 22 & 0x1FF) == kHiResSize / 32, "ours: pitch 512");
  Check((ours[2] & 0x1FFF) == kHiResSize - 1 && (ours[2] >> 13 & 0x1FFF) == kHiResSize - 1,
        "ours: 512x512");
  Check((ours[5] & 0xFFFFF000u) == base + kHiResBaseBytes, "ours: mips right after the base level");
  Check((ours[4] >> 6 & 0xF) == kHiResMaxLevel && !(ours[5] >> 11 & 1),
        "ours: levels 512 to 32, no packed tail");
  Check((ours[0] & ~(0x1FFu << 22)) == (kGameFetch[0] & ~(0x1FFu << 22)) &&
            (ours[1] & 0xFFF) == (kGameFetch[1] & 0xFFF) && ours[3] == kGameFetch[3] &&
            (ours[4] & ~(0xFu << 6)) == (kGameFetch[4] & ~(0xFu << 6)) &&
            (ours[5] & 0x7FF) == (kGameFetch[5] & 0x7FF) && (ours[2] >> 26) == (kGameFetch[2] >> 26),
        "ours: format, endian, swizzle, filters and the rest kept");
  Check(!IsGameSheetFetch(ours), "ours is not mistaken for the game's");

  // The guard: only the game's words or ours are ever replaced.
  Check(ClassifyHeader(kGameFetch, kGameFetch, ours) == Header::kGame, "header: the game's");
  Check(ClassifyHeader(ours, kGameFetch, ours) == Header::kOurs, "header: ours");
  FetchWords reused = kGameFetch;
  reused[1] ^= 0x1000;
  Check(ClassifyHeader(reused, kGameFetch, ours) == Header::kOther, "header: anything else");
  Check(ClassifyHeader(FetchWords{}, kGameFetch, FetchWords{}) == Header::kOther,
        "header: no texture of ours yet, zeros are not ours");
  Check(ClassifyHeader(other_size, other_size, ours) == Header::kOther,
        "header: remembered words that are not a sheet fetch are not the game's");
}

void TestLabels() {
  Check(KeyLabel("Space") == "SPACE", "Space");
  Check(KeyLabel("Return") == "ENTER", "Return");
  Check(KeyLabel("Escape") == "ESC", "Escape");
  Check(KeyLabel("Backspace") == "BKSP", "Backspace");
  Check(KeyLabel("Control") == "CTRL", "Control");
  Check(KeyLabel("Up") == "UP", "arrow keys keep their direction name");
  Check(KeyLabel("q") == "Q" && KeyLabel("F5") == "F5", "letters and F keys");
  Check(KeyLabel("Numpad7") == "NUM7", "numpad digits");
}

int CountDiff(const Image& a, const Image& b, const Rect& r) {
  int n = 0;
  for (int y = r.y0; y < r.y1; ++y) {
    for (int x = r.x0; x < r.x1; ++x) {
      if (std::memcmp(&a.rgba[(y * a.width + x) * 4], &b.rgba[(y * b.width + x) * 4], 4)) {
        ++n;
      }
    }
  }
  return n;
}

bool InAnyRect(int x, int y) {
  for (const Rect& r : kSpriteRects) {
    if (x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1) {
      return true;
    }
  }
  return false;
}

void TestSheet(const Font& font, const char* name) {
  const Image original = Synthetic();
  GlyphSet glyphs = DefaultGlyphs();
  glyphs[size_t(Sprite::kY)] = {};  // unbound: keeps the pad glyph
  const Image sheet = BuildSheet(original, glyphs, font);
  std::string what = std::string(name) + ": ";
  Check(CountDiff(sheet, original, kSpriteRects[size_t(Sprite::kY)]) == 0,
        (what + "an unbound sprite keeps the pad glyph").c_str());
  for (size_t i = 0; i < glyphs.size(); ++i) {
    if (glyphs[i].kind != Glyph::Kind::kKeep) {
      const Rect& r = kSpriteRects[i];
      Check(CountDiff(sheet, original, r) > r.Width() * r.Height() / 2,
            (what + "a bound sprite is redrawn").c_str());
    }
  }
  bool outside_untouched = true;
  for (int y = 0; y < kSheetSize; ++y) {
    for (int x = 0; x < kSheetSize; ++x) {
      if (!InAnyRect(x, y) &&
          std::memcmp(&sheet.rgba[(y * kSheetSize + x) * 4], &original.rgba[(y * kSheetSize + x) * 4], 4)) {
        outside_untouched = false;
      }
    }
  }
  Check(outside_untouched, (what + "nothing outside the sprite rectangles changes").c_str());

  // The label is drawn: a keycap face is light, its ink dark; find dark ink inside the A key face.
  const Rect& a = kSpriteRects[size_t(Sprite::kA)];
  int ink = 0;
  for (int y = a.y0 + a.Height() / 4; y < a.y1 - a.Height() / 3; ++y) {
    for (int x = a.x0 + 6; x < a.x1 - 6; ++x) {
      const uint8_t* p = &sheet.rgba[(y * kSheetSize + x) * 4];
      if (p[3] > 200 && p[0] < 90 && p[1] < 90 && p[2] < 110) {
        ++ink;
      }
    }
  }
  Check(ink > 20, (what + "the key label is drawn on the cap").c_str());
  // Every label character renders.
  for (const char* label : {"ABCDEFGHIJKLMNOPQRSTUVWXYZ", "0123456789", "-=+/*.,;[]\\'`"}) {
    const Image text = font.Render(label, 12.0f);
    int lit = 0;
    for (size_t i = 3; i < text.rgba.size(); i += 4) {
      lit += text.rgba[i] > 128;
    }
    Check(lit > 30, (what + "label characters render").c_str());
  }
}

// Partly covered texels (edges) in a rect of a sheet: few for a sheet drawn at its size, about
// twice as many for one scaled up.
int SoftTexels(const Image& sheet, Rect r, int scale) {
  int soft = 0;
  for (int y = r.y0 * scale; y < r.y1 * scale; ++y) {
    for (int x = r.x0 * scale; x < r.x1 * scale; ++x) {
      const uint8_t a = sheet.rgba[(static_cast<size_t>(y) * sheet.width + x) * 4 + 3];
      soft += a > 16 && a < 240;
    }
  }
  return soft;
}

void TestHiResSheet(const Font& font, const char* name) {
  const std::string what = std::string(name) + " 2x: ";
  const Image original = Synthetic();
  GlyphSet glyphs = DefaultGlyphs();
  glyphs[size_t(Sprite::kY)] = {};
  const Image sheet = BuildSheet(original, glyphs, font, kHiResScale);
  Check(sheet.width == kHiResSize && sheet.height == kHiResSize, (what + "512x512").c_str());
  // An unbound sprite is the game's, scaled: its centre texel matches the original's.
  const Rect& y = kSpriteRects[size_t(Sprite::kY)];
  const int cx = (y.x0 + y.x1) / 2, cy = (y.y0 + y.y1) / 2;
  const uint8_t* o = &original.rgba[(cy * kSheetSize + cx) * 4];
  const uint8_t* s = &sheet.rgba[((cy * 2 + 1) * kHiResSize + cx * 2 + 1) * 4];
  Check(std::abs(o[3] - s[3]) <= 8, (what + "an unbound sprite keeps the pad glyph").c_str());
  // Sharp: every drawn sprite is drawn at 512, not scaled up from 256. Scaled up, a sprite's edges
  // are about twice as wide.
  const Image upscaled = BuildSheet(BuildSheet(original, glyphs, font), {}, font, kHiResScale);
  for (Sprite sprite : {Sprite::kA, Sprite::kLB, Sprite::kRT, Sprite::kLStick}) {
    const Rect& r = kSpriteRects[size_t(sprite)];
    const int drawn = SoftTexels(sheet, r, kHiResScale);
    const int scaled = SoftTexels(upscaled, r, kHiResScale);
    Check(drawn * 10 < scaled * 7,
          (what + "sprite " + std::to_string(int(sprite)) + " is drawn at 2x (soft texels " +
           std::to_string(drawn) + " vs " + std::to_string(scaled) + " scaled up)")
              .c_str());
  }
  // The label is there at 2x as well.
  const Rect& a = kSpriteRects[size_t(Sprite::kA)];
  int ink = 0;
  for (int yy = (a.y0 + a.Height() / 4) * 2; yy < (a.y1 - a.Height() / 3) * 2; ++yy) {
    for (int xx = (a.x0 + 6) * 2; xx < (a.x1 - 6) * 2; ++xx) {
      const uint8_t* p = &sheet.rgba[(yy * kHiResSize + xx) * 4];
      ink += p[3] > 200 && p[0] < 90 && p[1] < 90 && p[2] < 110;
    }
  }
  Check(ink > 80, (what + "the key label is drawn on the cap").c_str());
}

void WriteTga(const std::string& path, const Image& image) {
  std::ofstream out(path, std::ios::binary);
  const uint8_t header[18] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                              static_cast<uint8_t>(image.width & 0xFF),
                              static_cast<uint8_t>(image.width >> 8),
                              static_cast<uint8_t>(image.height & 0xFF),
                              static_cast<uint8_t>(image.height >> 8), 32, 0x28};
  out.write(reinterpret_cast<const char*>(header), sizeof(header));
  for (size_t i = 0; i < image.rgba.size(); i += 4) {
    const char bgra[4] = {static_cast<char>(image.rgba[i + 2]), static_cast<char>(image.rgba[i + 1]),
                          static_cast<char>(image.rgba[i]), static_cast<char>(image.rgba[i + 3])};
    out.write(bgra, 4);
  }
}

// For the preview only: the sheet's texels from the .gam, in the form they take in guest memory
// (0x5E after the "ui_x360buttons" record name, each 32-bit word byte swapped). The port itself
// takes the sheet from memory (eatlead_glyphs.cpp), never from the disc.
std::vector<uint8_t> TextureFromGam(const std::string& path) {
  const std::vector<uint8_t> gam = ReadFile(path);
  static const char kName[] = "ui_x360buttons";
  for (size_t i = 0; i + sizeof(kName) + 0x5E + kTextureBytes < gam.size() && i < (8u << 20); ++i) {
    if (std::memcmp(&gam[i], kName, sizeof(kName)) == 0) {
      std::vector<uint8_t> t(gam.begin() + i + 0x5E, gam.begin() + i + 0x5E + kTextureBytes);
      for (size_t k = 0; k + 4 <= t.size(); k += 4) {
        std::swap(t[k], t[k + 3]);
        std::swap(t[k + 1], t[k + 2]);
      }
      return t;
    }
  }
  return {};
}

}  // namespace

int main(int argc, char** argv) {
  std::string font_path, preview, gam;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string flag = argv[i];
    if (flag == "--font") font_path = argv[i + 1];
    if (flag == "--preview") preview = argv[i + 1];
    if (flag == "--gam") gam = argv[i + 1];
  }
  if (font_path.empty()) {
    // Without --font, a common system font if there is one, so the TrueType path is covered too.
    for (const char* f : {"/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                          "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
                          "C:/Windows/Fonts/arialbd.ttf"}) {
      if (std::ifstream(f).good()) {
        font_path = f;
        break;
      }
    }
  }
  Font font = font_path.empty() ? Font() : Font(ReadFile(font_path));
  if (!font_path.empty() && !font.IsTrueType()) {
    std::printf("FAIL: font %s did not load\n", font_path.c_str());
    return 1;
  }
  if (!preview.empty()) {
    Image original{kSheetSize, kSheetSize, std::vector<uint8_t>(kSheetSize * kSheetSize * 4, 0)};
    if (!gam.empty()) {
      const std::vector<uint8_t> texture = TextureFromGam(gam);
      if (texture.empty()) {
        std::printf("no ui_x360buttons in %s\n", gam.c_str());
        return 1;
      }
      original = DecodeBaseLevel(texture);
      WriteTga(preview + ".pad.tga", original);
    }
    // Through the encoder and back, as the game will see it.
    const Image sheet = DecodeHiResBaseLevel(
        EncodeHiResTexture(BuildSheet(original, DefaultGlyphs(), font, kHiResScale)));
    WriteTga(preview, sheet);
    std::printf("wrote %s\n", preview.c_str());
    return 0;
  }
  TestTiling();
  TestHiResTexture();
  TestFetch();
  TestLabels();
  TestSheet(Font(), "pixel font");
  TestHiResSheet(Font(), "pixel font");
  if (font.IsTrueType()) {
    TestSheet(font, "truetype");
    TestHiResSheet(font, "truetype");
  }
  if (g_failures == 0) {
    std::printf("glyph_sheet_test: all passed%s\n", font.IsTrueType() ? " (with TrueType)" : "");
  }
  return g_failures == 0 ? 0 : 1;
}
