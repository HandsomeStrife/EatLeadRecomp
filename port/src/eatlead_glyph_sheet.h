// eatlead - keyboard and mouse button prompts: the replacement for the game's button sprite sheet.
//
// Every button prompt in the game (HUD hints, tutorials, menus) draws a sprite from one 256x256
// sheet, UI_Buttons_X360, at the fixed rectangles below. In keyboard and mouse mode the port writes
// its own sheet over that texture in guest memory: the same layout, each pad button's rectangle
// redrawn as the key or mouse button bound to it. Everything here is drawn at runtime. This file
// has no SDK or guest-memory dependency, so port/tests/glyph_sheet_test.cpp covers it.
// See notes/kbm.md section 7.

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace eatlead::glyphs {

inline constexpr int kSheetSize = 256;
// The texture block as it sits in guest memory (the port reads it there, through the texture's
// fetch constant): mips 256, 128, 64 and 32, then a packed tail (16 and
// smaller) left as it is. Texels are A, B, G, R bytes, Xenos 2D tiled.
inline constexpr uint32_t kMipOffsets[] = {0x0, 0x40000, 0x50000, 0x54000};
inline constexpr int kMipSizes[] = {256, 128, 64, 32};
inline constexpr uint32_t kTextureBytes = 0x56000;
inline constexpr uint32_t kBaseLevelBytes = 0x40000;

// The sprites of UI_Buttons_X360 (sprite records in Games/0000000100000001.gam, UVs x 256).
enum class Sprite : uint8_t {
  kA,
  kX,
  kB,
  kY,
  kBack,
  kStart,
  kLStick,
  kRStick,
  kLB,
  kRB,
  kRT,
  kLT,
  kDpadRight,
  kDpadLeft,
  kDpadDown,
  kDpadUp,
  kL3,
  kR3,
  kDpadLeftRight,
  kDpadUpDown,
  kCount,
};

struct Rect {
  int x0, y0, x1, y1;  // x1 / y1 exclusive
  int Width() const { return x1 - x0; }
  int Height() const { return y1 - y0; }
};

inline constexpr std::array<Rect, static_cast<size_t>(Sprite::kCount)> kSpriteRects = {{
    {0, 0, 46, 44},        // A        UI_Button1 (also UI_ButtonConfirm)
    {48, 0, 94, 45},       // X        UI_Button3
    {97, 0, 143, 45},      // B        UI_Button2 (also UI_ButtonBack)
    {146, 0, 192, 45},     // Y        UI_Button4
    {0, 53, 47, 92},       // BACK     UI_ButtonStart2
    {50, 53, 96, 92},      // START    UI_ButtonStart1
    {99, 48, 147, 92},     // L stick  UI_ButtonLStick
    {150, 48, 197, 92},    // R stick  UI_ButtonRStick
    {0, 107, 48, 129},     // LB       UI_ButtonL1
    {50, 107, 96, 128},    // RB       UI_ButtonR1
    {99, 98, 145, 138},    // RT       UI_ButtonR2
    {147, 98, 193, 138},   // LT       UI_ButtonL2
    {0, 141, 46, 187},     // d-pad right
    {50, 141, 96, 187},    // d-pad left
    {100, 141, 146, 187},  // d-pad down
    {149, 141, 195, 187},  // d-pad up
    {2, 191, 50, 239},     // L3       UI_ButtonL3
    {52, 191, 99, 239},    // R3       UI_ButtonR3
    {105, 192, 151, 238},  // d-pad left/right
    {153, 192, 199, 238},  // d-pad up/down
}};

// What one sprite shows in keyboard and mouse mode.
struct Glyph {
  enum class Kind : uint8_t {
    kKeep,       // nothing bound: keep the pad glyph
    kKey,        // one keycap, labels[0]
    kMouse,      // a mouse with a button lit: mouse_button 0 left, 1 right, 2 middle
    kWheel,      // a mouse with the wheel lit, wheel_sign +1 up / -1 down
    kTwoKeys,    // two keycaps side by side, labels[0] and labels[1]
    kMoveKeys,   // a WASD cluster: labels forward, left, back, right
    kMouseMove,  // a mouse with movement arrows (aim)
  };
  Kind kind = Kind::kKeep;
  std::array<std::string, 4> labels{};
  int mouse_button = 0;
  int wheel_sign = 0;

  bool operator==(const Glyph&) const = default;
};

using GlyphSet = std::array<Glyph, static_cast<size_t>(Sprite::kCount)>;

// Straight-alpha RGBA, row major, top row first.
struct Image {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> rgba;
};

// A TrueType font for the labels (bytes of a .ttf), or none for the built-in pixel font.
class Font {
 public:
  Font() = default;
  explicit Font(std::vector<uint8_t> ttf);
  ~Font();
  Font(Font&&) noexcept;
  Font& operator=(Font&&) noexcept;
  bool IsTrueType() const { return impl_ != nullptr; }

  // Coverage of text rendered with its cap height `cap_px`, as an alpha image.
  Image Render(std::string_view text, float cap_px) const;

 private:
  struct Impl;
  Impl* impl_ = nullptr;
};

// Short label for a key as bindings name it ("Space" -> "SPACE", "Return" -> "ENTER").
// Arrow keys come back as "UP", "DOWN", "LEFT", "RIGHT", which draw as arrows.
std::string KeyLabel(std::string_view key_name);

// The texture block (all mips, tiled, guest byte order) to linear RGBA of the base level.
Image DecodeBaseLevel(std::span<const uint8_t> texture);
// Encodes a 256x256 sheet into a copy of the original texture block: the base level and the
// 128 / 64 / 32 mips (box filtered) are replaced, the packed tail is kept.
std::vector<uint8_t> EncodeTexture(const Image& sheet, std::span<const uint8_t> original);

// The keyboard and mouse sheet: the original sheet with every bound sprite redrawn.
Image BuildSheet(const Image& original, const GlyphSet& glyphs, const Font& font);

// The part of the block the port replaces (every level but the packed tail).
inline constexpr uint32_t kReplacedBytes = 0x55000;

// What a located copy of the sheet holds now, over kReplacedBytes: the game's sheet, the sheet the
// port last wrote there, or something else (the memory was freed and reused, or the game is
// rewriting it).
enum class Content : uint8_t { kOriginal, kWritten, kOther };
Content Classify(std::span<const uint8_t> current, std::span<const uint8_t> original,
                 std::span<const uint8_t> written);
// Whether to write `desired` over a copy: only over the game's sheet or our own, never over
// anything else, and not when it is already there.
bool ShouldWrite(Content content, std::span<const uint8_t> current,
                 std::span<const uint8_t> desired);

// Xenos 2D tiling (32 bit texels): byte offset of texel (x, y) in a tiled level of `pitch`
// texels per row (a multiple of 32).
uint32_t TiledOffset(int x, int y, int pitch);

}  // namespace eatlead::glyphs
