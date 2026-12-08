// eatlead launcher - source identification

#include "probe.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <string_view>
#include <vector>

namespace eatlead::launcher {

namespace {

constexpr uint32_t kExecutionInfoKey = 0x00040006;
constexpr size_t kMaxXexHeader = 1u << 20;

uint32_t Be32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | uint32_t(p[3]);
}

bool StartsWith(std::span<const uint8_t> data, std::string_view magic) {
  return data.size() >= magic.size() && std::memcmp(data.data(), magic.data(), magic.size()) == 0;
}

ProbeResult Reject(ProbeVerdict verdict, std::string headline, std::string detail) {
  ProbeResult result;
  result.verdict = verdict;
  result.headline = std::move(headline);
  result.detail = std::move(detail);
  return result;
}

constexpr std::string_view kHowToDump =
    "See \"How do I get my game file?\" for the ways to make a full copy of your disc.";

std::string TitleText(uint32_t id) { return std::format("{:08X}", id); }

/** Classifies a file that has no XDVDFS partition. */
ProbeResult ClassifyNonXbox(FileReader& reader, const fs::path& path) {
  std::array<uint8_t, 64> head{};
  const size_t head_size = static_cast<size_t>(std::min<uint64_t>(head.size(), reader.Size()));
  reader.ReadAt(0, head.data(), head_size);
  const std::span<const uint8_t> bytes(head.data(), head_size);
  if (StartsWith(bytes, "PK\x03\x04") || StartsWith(bytes, "7z\xBC\xAF\x27\x1C") ||
      StartsWith(bytes, "Rar!\x1A\x07")) {
    return Reject(ProbeVerdict::kArchive, "This is a compressed (zipped) file.",
                  "Right-click it and choose \"Extract All\" (or use 7-Zip), then choose the .iso "
                  "file that comes out of it.");
  }
  if (StartsWith(bytes, "\x7FPKG")) {
    return Reject(ProbeVerdict::kPs3, "This is from the PlayStation 3 version.",
                  "This only works with the Xbox 360 version of Eat Lead: The Return of Matt Hazard.");
  }
  if (StartsWith(bytes, "CON ") || StartsWith(bytes, "LIVE") || StartsWith(bytes, "PIRS")) {
    return Reject(ProbeVerdict::kStfsPackage, "This is an Xbox 360 download, not the disc.",
                  "This needs a copy of the Xbox 360 disc, as an .iso file.");
  }
  if (StartsWith(bytes, "XEX2")) {
    return Reject(ProbeVerdict::kNotDiscImage, "This is just one file from the game.",
                  "Choose the .iso file of the whole disc instead (or the whole folder it came from).");
  }
  // ISO 9660: "CD001" at sector 16. The PS3 disc's volume id is PS3VOLUME. An Xbox 360 disc read
  // in a PC drive only shows its small ISO 9660 video partition.
  uint8_t pvd[2048];
  if (reader.ReadAt(16 * kSectorSize, pvd, sizeof(pvd)) && std::memcmp(pvd + 1, "CD001", 5) == 0) {
    const std::string_view volume(reinterpret_cast<const char*>(pvd + 40), 32);
    bool ps3 = volume.starts_with("PS3VOLUME");
    if (!ps3) {
      // Look for PS3_DISC.SFB / PS3_GAME in the first directory sectors.
      std::vector<uint8_t> area(static_cast<size_t>(std::min<uint64_t>(reader.Size(), 2u << 20)));
      if (reader.ReadAt(0, area.data(), area.size())) {
        const std::string_view text(reinterpret_cast<const char*>(area.data()), area.size());
        ps3 = text.find("PS3_DISC.SFB") != std::string_view::npos ||
              text.find("PS3_GAME") != std::string_view::npos;
      }
    }
    if (ps3) {
      return Reject(ProbeVerdict::kPs3, "This is the PlayStation 3 version of Eat Lead.",
                    "This only works with the Xbox 360 version. The PS3 version can't be used.");
    }
    return Reject(ProbeVerdict::kVideoPartitionOnly,
                  "This copy only has the \"play this disc on Xbox 360\" message, not the game.",
                  std::format("That happens when a 360 disc is copied in a normal PC DVD drive: PC "
                              "drives can't read the game part. {}",
                              kHowToDump));
  }
  (void)path;
  return Reject(ProbeVerdict::kNotDiscImage, "This isn't a copy of an Xbox 360 disc.",
                "Choose the .iso file you made from your Eat Lead disc.");
}

/** Checks the executable of an opened source against the manifest. */
ProbeResult CheckExecutable(std::unique_ptr<GameSource> source, const DiscManifest& manifest,
                            bool is_image) {
  const ManifestFile* expected = manifest.EntryFile();
  const SourceFile* xex = source->Find(manifest.Entry());
  if (!xex) {
    if (source->Find("default.xbe")) {
      return Reject(ProbeVerdict::kOriginalXbox, "This is an original Xbox game, not Xbox 360.",
                    "This only works with the Xbox 360 disc of Eat Lead: The Return of Matt Hazard.");
    }
    if (source->Find("PS3_DISC.SFB") || source->Find("PS3_GAME/PARAM.SFO") ||
        source->Find("USRDIR/EBOOT.BIN")) {
      return Reject(ProbeVerdict::kPs3, "This is the PlayStation 3 version of Eat Lead.",
                    "This only works with the Xbox 360 version. The PS3 version can't be used.");
    }
    return Reject(ProbeVerdict::kNoExecutable,
                  is_image ? "This doesn't look like an Xbox 360 game."
                           : "This folder doesn't have the game in it.",
                  is_image ? "Choose the .iso file you made from your Eat Lead disc."
                           : "Choose the folder that has the game's files directly inside it, or "
                             "the .iso file.");
  }
  if (auto* image = dynamic_cast<DiscImageSource*>(source.get());
      image && image->ExtentEnd() > image->ImageSize()) {
    return Reject(ProbeVerdict::kTruncated, "This game file is incomplete.",
                  std::format("It's {:.1f} GB but should be at least {:.1f} GB, so the copy probably "
                              "didn't finish. Copy it again from where you made it.",
                              image->ImageSize() / 1e9, image->ExtentEnd() / 1e9));
  }
  std::vector<uint8_t> header(static_cast<size_t>(std::min<uint64_t>(xex->size, kMaxXexHeader)));
  if (header.empty() || !source->Read(*xex, 0, header.data(), header.size())) {
    return Reject(ProbeVerdict::kUnreadable, "The game file couldn't be read.",
                  is_image ? "It may be damaged or still copying. Copy it again from where you made it."
                           : "Check the folder is still there and try again.");
  }
  const std::optional<XexInfo> info = ParseXexHeader(header);
  if (info && info->title_id != manifest.TitleId()) {
    ProbeResult result = Reject(
        ProbeVerdict::kWrongGame,
        "This is a different Xbox 360 game.",
        std::format("This only works with {}. (Game code {}.)", manifest.Name(), TitleText(info->title_id)));
    result.xex = info;
    return result;
  }
  // Hash the whole executable (a few MB).
  Xxh3Hasher hasher;
  std::vector<uint8_t> buffer(1u << 20);
  for (uint64_t pos = 0; pos < xex->size;) {
    const size_t chunk = static_cast<size_t>(std::min<uint64_t>(buffer.size(), xex->size - pos));
    if (!source->Read(*xex, pos, buffer.data(), chunk)) {
      return Reject(ProbeVerdict::kUnreadable, "The game file couldn't be read.",
                    "It may be damaged. Copy it again from where you made it.");
    }
    hasher.Update(buffer.data(), chunk);
    pos += chunk;
  }
  if (!expected || xex->size != expected->size || !expected->Accepts(hasher.Final())) {
    ProbeResult result = Reject(
        ProbeVerdict::kUnknownExecutable,
        "This is Eat Lead, but a different version of it.",
        "It may be from another country, or the copy was changed. This build only works with the "
        "USA/Europe disc. Press \"Report a problem\" to send us the details so we can look at it.");
    result.xex = info;
    return result;
  }
  ProbeResult result;
  result.verdict = ProbeVerdict::kOk;
  result.is_image = is_image;
  result.headline = std::format("We found your game: {}.", manifest.Name());
  result.xex = info;
  result.source = std::move(source);
  return result;
}

}  // namespace

std::optional<XexInfo> ParseXexHeader(std::span<const uint8_t> header) {
  if (header.size() < 24 || !StartsWith(header, "XEX2")) return std::nullopt;
  const uint32_t count = Be32(header.data() + 20);
  if (count > 4096 || 24 + uint64_t(count) * 8 > header.size()) return std::nullopt;
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t* record = header.data() + 24 + i * 8;
    if (Be32(record) != kExecutionInfoKey) continue;
    const uint32_t offset = Be32(record + 4);
    if (uint64_t(offset) + 16 > header.size()) return std::nullopt;
    const uint8_t* info = header.data() + offset;
    return XexInfo{.title_id = Be32(info + 12), .media_id = Be32(info), .version = Be32(info + 4)};
  }
  return std::nullopt;
}

ProbeResult ProbeSource(const fs::path& path, const DiscManifest& manifest) {
  std::error_code ec;
  const fs::file_status status = fs::status(path, ec);
  if (ec || !fs::exists(status)) {
    return Reject(ProbeVerdict::kNotFound, "That file can't be found.", "It may have been moved or deleted.");
  }
  if (fs::is_directory(status)) {
    auto folder = FolderSource::Open(path);
    if (!folder) {
      return Reject(ProbeVerdict::kUnreadable, "The folder can't be read.", folder.error());
    }
    return CheckExecutable(std::move(*folder), manifest, false);
  }
  FileReader reader;
  if (auto opened = reader.Open(path); !opened) {
    return Reject(ProbeVerdict::kUnreadable, "The file can't be read.", opened.error());
  }
  if (!FindXdvdfsPartition(reader)) {
    return ClassifyNonXbox(reader, path);
  }
  reader.Close();
  auto image = DiscImageSource::Open(path);
  if (!image) {
    return Reject(ProbeVerdict::kUnreadable, "The disc image is damaged or incomplete.",
                  image.error());
  }
  return CheckExecutable(std::move(*image), manifest, true);
}

}  // namespace eatlead::launcher
