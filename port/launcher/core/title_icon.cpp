// eatlead launcher - the game's own icon for the player's shortcuts. See title_icon.h.

#include "title_icon.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace eatlead::launcher {

namespace {

constexpr std::array<uint8_t, 8> kPngSignature = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
constexpr size_t kMaxPngBytes = 1u << 20;  // The disc's is a few KB.
constexpr uint32_t kMaxIcoSide = 256;
constexpr size_t kIcoHeaderBytes = 6 + 16;

uint32_t ReadBe32(const uint8_t* p) {
  return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3];
}

void PutLe16(std::vector<uint8_t>& out, uint16_t value) {
  out.push_back(static_cast<uint8_t>(value));
  out.push_back(static_cast<uint8_t>(value >> 8));
}

void PutLe32(std::vector<uint8_t>& out, uint32_t value) {
  PutLe16(out, static_cast<uint16_t>(value));
  PutLe16(out, static_cast<uint16_t>(value >> 16));
}

}  // namespace

fs::path TitleIconPath(const LauncherPaths& paths) {
  // Recomp Launcher players have none of the installer's shortcuts, and only the launcher's folders.
  if (paths.portable || paths.recomp_launcher || paths.local_root.empty()) return {};
  return paths.local_root / kTitleIconName;
}

std::optional<PngSize> ReadPngSize(std::span<const uint8_t> png) {
  // Signature, then the IHDR chunk: length 13, "IHDR", width, height.
  if (png.size() < 8 + 8 + 13 || !std::equal(kPngSignature.begin(), kPngSignature.end(), png.begin())) {
    return std::nullopt;
  }
  if (ReadBe32(png.data() + 8) != 13 || std::memcmp(png.data() + 12, "IHDR", 4) != 0) {
    return std::nullopt;
  }
  const PngSize size{ReadBe32(png.data() + 16), ReadBe32(png.data() + 20)};
  if (size.width == 0 || size.height == 0) return std::nullopt;
  return size;
}

std::optional<std::vector<uint8_t>> WrapPngAsIco(std::span<const uint8_t> png) {
  const std::optional<PngSize> size = ReadPngSize(png);
  if (!size || size->width > kMaxIcoSide || size->height > kMaxIcoSide || png.size() > kMaxPngBytes) {
    return std::nullopt;
  }
  std::vector<uint8_t> ico;
  ico.reserve(kIcoHeaderBytes + png.size());
  PutLe16(ico, 0);  // Reserved.
  PutLe16(ico, 1);  // Icon.
  PutLe16(ico, 1);  // One image.
  // Width and height in one byte each, 0 meaning 256.
  ico.push_back(static_cast<uint8_t>(size->width == kMaxIcoSide ? 0 : size->width));
  ico.push_back(static_cast<uint8_t>(size->height == kMaxIcoSide ? 0 : size->height));
  ico.push_back(0);  // No palette.
  ico.push_back(0);  // Reserved.
  PutLe16(ico, 1);   // Planes.
  PutLe16(ico, 32);  // Bits per pixel.
  PutLe32(ico, static_cast<uint32_t>(png.size()));
  PutLe32(ico, static_cast<uint32_t>(kIcoHeaderBytes));
  ico.insert(ico.end(), png.begin(), png.end());
  return ico;
}

IconWrite WriteIconIfChanged(const fs::path& path, std::span<const uint8_t> ico, std::string* error) {
  if (path.empty() || ico.empty()) {
    if (error) *error = "no icon file to write";
    return IconWrite::kFailed;
  }
  if (auto existing = ReadWholeFile(path, kMaxPngBytes + kIcoHeaderBytes);
      existing && std::ranges::equal(*existing, ico)) {
    return IconWrite::kUnchanged;
  }
  const std::string_view bytes(reinterpret_cast<const char*>(ico.data()), ico.size());
  if (auto written = WriteFileAtomic(path, bytes); !written) {
    if (error) *error = written.error();
    return IconWrite::kFailed;
  }
  return IconWrite::kWritten;
}

}  // namespace eatlead::launcher
