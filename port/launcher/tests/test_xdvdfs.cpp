// eatlead launcher tests - the XDVDFS reader and source identification

#include "core/game_source.h"
#include "core/probe.h"
#include "fixtures.h"

using namespace eatlead::launcher;

namespace {

fs::path WriteImage(const std::string& name, const std::vector<uint8_t>& image) {
  const fs::path path = test::TempDir(name) / "game.iso";
  test::WriteBytes(path, image);
  return path;
}

}  // namespace

TEST(xdvdfs_lists_and_reads_every_file) {
  const auto files = test::FakeGame();
  for (const uint64_t partition : {uint64_t(0), uint64_t(0x20600)}) {
    const fs::path path = WriteImage("xdvdfs_read", test::BuildXiso(files, partition));
    auto image = DiscImageSource::Open(path);
    CHECK(image.has_value());
    if (!image) return;
    CHECK_EQ((*image)->PartitionOffset(), partition);
    CHECK_EQ((*image)->Files().size(), files.size());
    for (const auto& [name, data] : files) {
      const SourceFile* file = (*image)->Find(name);
      CHECK(file != nullptr);
      if (!file) continue;
      CHECK_EQ(file->size, uint64_t(data.size()));
      std::vector<uint8_t> read(data.size());
      CHECK(data.empty() || (*image)->Read(*file, 0, read.data(), read.size()));
      CHECK(read == data);
    }
    // Read order follows the image layout.
    const auto& listed = (*image)->Files();
    for (size_t i = 1; i < listed.size(); ++i) CHECK(listed[i - 1].offset <= listed[i].offset);
    CHECK((*image)->ExtentEnd() <= (*image)->ImageSize());
  }
}

TEST(xdvdfs_rejects_a_directory_loop) {
  auto image = test::BuildXiso({{"a.bin", test::Pattern(10, 1)}, {"b.bin", test::Pattern(10, 2)}});
  // The root table is at sector 33: entry 0 ("a.bin", 20 bytes) links right to entry 1 at dword 5.
  // Point entry 1's left child back at itself.
  const size_t entry1 = 33 * 2048 + 20;
  image[entry1] = 5;
  const fs::path path = WriteImage("xdvdfs_loop", image);
  const auto opened = DiscImageSource::Open(path);
  CHECK(!opened.has_value());
  // Rejected by the cycle check, not only by the file-count backstop.
  CHECK(!opened && opened.error().find("damaged") != std::string::npos);
}

TEST(probe_accepts_image_and_folder) {
  const auto files = test::FakeGame();
  const auto manifest = test::ManifestFor(files);
  const fs::path image = WriteImage("probe_ok", test::BuildXiso(files, 0x20600));
  ProbeResult result = ProbeSource(image, manifest);
  CHECK(result.Ok());
  CHECK(result.is_image);
  CHECK(result.xex && result.xex->title_id == test::kTitle);

  const fs::path folder = test::TempDir("probe_folder");
  for (const auto& [name, data] : files) test::WriteBytes(folder / name, data);
  result = ProbeSource(folder, manifest);
  CHECK(result.Ok());
  CHECK(!result.is_image);
}

TEST(probe_explains_wrong_sources) {
  const auto files = test::FakeGame();
  const auto manifest = test::ManifestFor(files);
  const auto verdict = [&](const std::string& name, const std::vector<uint8_t>& bytes) {
    return ProbeSource(WriteImage(name, bytes), manifest).verdict;
  };
  // Another Xbox 360 game.
  auto other = files;
  other["default.xex"] = test::FakeXex(0x4D5307E6, 64 * 1024);
  CHECK(verdict("wrong_game", test::BuildXiso(other)) == ProbeVerdict::kWrongGame);
  // Eat Lead, but an executable we haven't seen.
  auto modified = files;
  modified["default.xex"] = test::FakeXex(test::kTitle, 64 * 1024, 99);
  CHECK(verdict("unknown_xex", test::BuildXiso(modified)) == ProbeVerdict::kUnknownExecutable);
  // The PS3 version, by volume id and by its folders.
  CHECK(verdict("ps3", test::BuildIso9660("PS3VOLUME")) == ProbeVerdict::kPs3);
  auto ps3_named = test::BuildIso9660("EATLEAD");
  std::memcpy(ps3_named.data() + 20 * 2048, "PS3_DISC.SFB", 12);
  CHECK(verdict("ps3_named", ps3_named) == ProbeVerdict::kPs3);
  // An Xbox 360 disc read in a PC drive: only the video partition.
  CHECK(verdict("video", test::BuildIso9660("XBOX360")) == ProbeVerdict::kVideoPartitionOnly);
  // Archives, packages, an original Xbox disc, random bytes.
  CHECK(verdict("zip", {'P', 'K', 3, 4, 0, 0, 0, 0}) == ProbeVerdict::kArchive);
  CHECK(verdict("7z", {'7', 'z', 0xBC, 0xAF, 0x27, 0x1C, 0, 0}) == ProbeVerdict::kArchive);
  CHECK(verdict("stfs", {'C', 'O', 'N', ' ', 0, 0}) == ProbeVerdict::kStfsPackage);
  CHECK(verdict("pkg", {0x7F, 'P', 'K', 'G', 0}) == ProbeVerdict::kPs3);
  CHECK(verdict("xbox1", test::BuildXiso({{"default.xbe", test::Pattern(100, 1)}})) ==
        ProbeVerdict::kOriginalXbox);
  CHECK(verdict("noexe", test::BuildXiso({{"readme.txt", test::Pattern(100, 1)}})) ==
        ProbeVerdict::kNoExecutable);
  CHECK(verdict("random", test::Pattern(200000, 9)) == ProbeVerdict::kNotDiscImage);
  // A truncated image: cut inside the big file.
  auto image = test::BuildXiso(files);
  image.resize(image.size() - 100000);
  CHECK(verdict("truncated", image) == ProbeVerdict::kTruncated);
  // Missing.
  CHECK(ProbeSource("/nonexistent/eatlead.iso", manifest).verdict == ProbeVerdict::kNotFound);
}

TEST(probe_messages_name_the_problem) {
  const auto files = test::FakeGame();
  const auto manifest = test::ManifestFor(files);
  const auto ps3 = ProbeSource(WriteImage("msg_ps3", test::BuildIso9660("PS3VOLUME")), manifest);
  CHECK(ps3.headline.find("PlayStation 3") != std::string::npos);
  CHECK(ps3.detail.find("Xbox 360") != std::string::npos);
  auto other = files;
  other["default.xex"] = test::FakeXex(0x4D5307E6, 64 * 1024);
  const auto wrong = ProbeSource(WriteImage("msg_wrong", test::BuildXiso(other)), manifest);
  CHECK(wrong.detail.find("4D5307E6") != std::string::npos);
  CHECK(wrong.headline.find("different Xbox 360 game") != std::string::npos);
}

TEST(xex_header_parse) {
  const auto xex = test::FakeXex(0x445007EB, 4096);
  const auto info = ParseXexHeader(xex);
  CHECK(info && info->title_id == 0x445007EB && info->media_id == 0x12345678);
  CHECK(!ParseXexHeader(std::vector<uint8_t>(16, 0)));
  auto broken = xex;
  broken[20] = 0xFF;  // Absurd record count.
  CHECK(!ParseXexHeader(broken));
}
