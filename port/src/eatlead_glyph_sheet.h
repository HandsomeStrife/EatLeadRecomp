// eatlead - keyboard and mouse button prompts: the replacement for the game's button sprite sheet.
//
// Every button prompt in the game (HUD hints, tutorials, menus) draws a sprite from one 256x256
// sheet, UI_Buttons_X360, at the fixed rectangles below. In keyboard and mouse mode the port points
// the sheet's texture fetch constant at a sheet of its own: the same layout at twice the size
// (512x512, so it stays sharp at 2x render scale), each pad button's rectangle redrawn as the key or
// mouse button bound to it. Everything here is drawn at runtime. This file has no SDK or
// guest-memory dependency, so port/tests/glyph_sheet_test.cpp covers it.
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
// The game's texture block as it sits in guest memory (the port reads it there, through the
// texture's fetch constant, and never writes it): base level, mips 128 to 32, then a packed tail.
// Texels are A, B, G, R bytes, Xenos 2D tiled.
inline constexpr uint32_t kTextureBytes = 0x56000;
inline constexpr uint32_t kBaseLevelBytes = 0x40000;

// The port's sheet: 2x, 512x512, tiled like the game's. The base level, then from the mip address
// the 256, 128, 64 and 32 levels; the fetch constant stops at the 32 level, so there is no packed
// tail. Texel bytes as the game's (A, B, G, R), so the game's format, endian and swizzle still fit.
inline constexpr int kHiResScale = 2;
inline constexpr int kHiResSize = kSheetSize * kHiResScale;
inline constexpr uint32_t kHiResBaseBytes = 0x100000;
inline constexpr uint32_t kHiResMipOffsets[] = {0x0, 0x40000, 0x50000, 0x54000};  // from the mips
inline constexpr int kHiResMipSizes[] = {256, 128, 64, 32};
inline constexpr uint32_t kHiResMipBytes = 0x55000;
inline constexpr uint32_t kHiResTextureBytes = kHiResBaseBytes + kHiResMipBytes;
inline constexpr uint32_t kHiResMaxLevel = 4;  // 512 .. 32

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

// The keyboard and mouse sheet at `scale` times the original's size: the original scaled up, with
// every bound sprite drawn again at the full size.
Image BuildSheet(const Image& original, const GlyphSet& glyphs, const Font& font, int scale = 1);

// A kHiResSize sheet as the port's texture: base level and mips, tiled, guest byte order.
std::vector<uint8_t> EncodeHiResTexture(const Image& sheet);
// Its base level back to linear RGBA (for tests).
Image DecodeHiResBaseLevel(std::span<const uint8_t> texture);

// A texture fetch constant, six dwords in host order.
using FetchWords = std::array<uint32_t, 6>;
// The game's sheet: a tiled 2D texture fetch of format 8:8:8:8, 256x256, with a base address.
bool IsGameSheetFetch(const FetchWords& w);
// The game's fetch constant pointed at the port's texture at physical address `base`: base, pitch,
// size, mip address and levels changed, everything else (format, endian, swizzle, filters) kept.
FetchWords HiResFetch(const FetchWords& game, uint32_t base);
// What the sheet's fetch constant holds: the game's, the port's, or something else.
enum class Header : uint8_t { kGame, kOurs, kOther };
Header ClassifyHeader(const FetchWords& current, const FetchWords& game, const FetchWords& ours);

// Xenos 2D tiling (32 bit texels): byte offset of texel (x, y) in a tiled level of `pitch`
// texels per row (a multiple of 32).
uint32_t TiledOffset(int x, int y, int pitch);

}  // namespace eatlead::glyphs
