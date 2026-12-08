// Tests for port/src/eatlead_glyph_sheet.{h,cpp}. No SDK and no game data: the "original" sheet is
// synthetic. Run with port/tests/run_unit_tests.sh.
//
//   glyph_sheet_test                      run the tests
//   glyph_sheet_test --font F.ttf         also run them with a TrueType font
//   glyph_sheet_test --preview OUT.tga [--font F.ttf] [--gam PATH]
//       write the keyboard and mouse sheet for the default bindings, over the real sheet when the
//       game's .gam is given (read at run time, never stored), for looking at.
// test-sources: eatlead_glyph_sheet.cpp
// test-needs: imgui

#include "eatlead_glyph_sheet.h"

#include <algorithm>
#include <cstdio>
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

void TestRoundTrip() {
  const Image image = Synthetic();
  std::vector<uint8_t> original(kTextureBytes, 0xA5);
  const std::vector<uint8_t> texture = EncodeTexture(image, original);
  Check(texture.size() == kTextureBytes, "encoded size is the whole block");
  const Image back = DecodeBaseLevel(texture);
  Check(back.rgba == image.rgba, "base level round trips");
  bool tail_kept = true;
  for (uint32_t i = 0x55000; i < kTextureBytes; ++i) {
    tail_kept = tail_kept && texture[i] == 0xA5;
  }
  Check(tail_kept, "the packed mip tail is left as it was");
  // Byte order in guest memory is B, A, R, G.
  Image one{kSheetSize, kSheetSize, std::vector<uint8_t>(kSheetSize * kSheetSize * 4, 0)};
  one.rgba[0] = 0x11;  // R
  one.rgba[1] = 0x22;  // G
  one.rgba[2] = 0x33;  // B
  one.rgba[3] = 0x44;  // A
  const std::vector<uint8_t> t1 = EncodeTexture(one, original);
  const uint32_t o = TiledOffset(0, 0, 256);
  Check(t1[o] == 0x44 && t1[o + 1] == 0x33 && t1[o + 2] == 0x22 && t1[o + 3] == 0x11,
        "texel bytes are A, B, G, R");
  // Mips are filled: the 128 level of a uniform image is that colour.
  Image flat{kSheetSize, kSheetSize, std::vector<uint8_t>(kSheetSize * kSheetSize * 4)};
  for (size_t i = 0; i < flat.rgba.size(); i += 4) {
    flat.rgba[i] = 200;
    flat.rgba[i + 1] = 100;
    flat.rgba[i + 2] = 50;
    flat.rgba[i + 3] = 255;
  }
  const std::vector<uint8_t> t2 = EncodeTexture(flat, original);
  const uint32_t m = 0x40000 + TiledOffset(5, 7, 128);
  Check(t2[m] == 255 && t2[m + 1] == 50 && t2[m + 2] == 100 && t2[m + 3] == 200,
        "128 mip is written");
  const uint32_t m32 = 0x54000 + TiledOffset(31, 31, 32);
  Check(t2[m32] == 255, "32 mip is written");
}

void TestWriteGuard() {
  std::vector<uint8_t> original(kTextureBytes, 1), ours(kTextureBytes, 2), other(kTextureBytes, 3);
  std::vector<uint8_t> almost = original;
  almost[kReplacedBytes - 1] ^= 0xFF;  // one byte off at the end of the replaced part
  std::vector<uint8_t> tail_only = original;
  tail_only[kReplacedBytes] ^= 0xFF;  // the packed tail is not compared
  Check(Classify(original, original, ours) == Content::kOriginal, "game sheet");
  Check(Classify(ours, original, ours) == Content::kWritten, "our sheet");
  Check(Classify(other, original, ours) == Content::kOther, "reused memory");
  Check(Classify(almost, original, ours) == Content::kOther, "one byte off is not the sheet");
  Check(Classify(tail_only, original, ours) == Content::kOriginal, "the tail is not compared");
  Check(Classify(ours, original, {}) == Content::kOther, "nothing written yet: ours is unknown");
  Check(ShouldWrite(Content::kOriginal, original, ours), "swap the game's sheet for ours");
  Check(ShouldWrite(Content::kWritten, ours, original), "put the game's sheet back");
  Check(!ShouldWrite(Content::kOther, other, ours), "never write over reused memory");
  Check(!ShouldWrite(Content::kWritten, ours, ours), "no write when it is already there");
  Check(!ShouldWrite(Content::kOriginal, original, {}), "no write of an empty sheet");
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
      // Through the encoder and back, as the game will see it.
      original = DecodeBaseLevel(EncodeTexture(original, texture));
      WriteTga(preview + ".pad.tga", original);
    }
    const Image sheet = BuildSheet(original, DefaultGlyphs(), font);
    WriteTga(preview, sheet);
    std::printf("wrote %s\n", preview.c_str());
    return 0;
  }
  TestTiling();
  TestRoundTrip();
  TestLabels();
  TestWriteGuard();
  TestSheet(Font(), "pixel font");
  if (font.IsTrueType()) {
    TestSheet(font, "truetype");
  }
  if (g_failures == 0) {
    std::printf("glyph_sheet_test: all passed%s\n", font.IsTrueType() ? " (with TrueType)" : "");
  }
  return g_failures == 0 ? 0 : 1;
}
