// eatlead launcher tests - noticing an Xbox 360 game disc in the PC's own drive

#include "core/optical_disc.h"
#include "test.h"

using namespace eatlead::launcher;

namespace {

// The 360 video partition as a PC drive shows it: a small DVD-Video volume.
OpticalVolume XboxDisc(uint64_t size = 390ull << 20) {
  OpticalVolume volume;
  volume.root = "D:\\";
  volume.total_bytes = size;
  volume.has_video_ts = true;
  return volume;
}

}  // namespace

TEST(disc_xbox_video_partition_is_recognised) {
  CHECK(ClassifyOpticalVolume(XboxDisc()) == DriveDisc::kXbox360VideoOnly);
  CHECK(ClassifyOpticalVolume(XboxDisc(7ull << 20)) == DriveDisc::kXbox360VideoOnly);
  CHECK(ClassifyOpticalVolume(XboxDisc(kMaxVideoPartition)) == DriveDisc::kXbox360VideoOnly);
}

TEST(disc_film_dvd_is_not_an_xbox_disc) {
  // A film is gigabytes of DVD-Video: the same layout, far too big.
  CHECK(ClassifyOpticalVolume(XboxDisc(kMaxVideoPartition + 1)) == DriveDisc::kNone);
  CHECK(ClassifyOpticalVolume(XboxDisc(4500ull << 20)) == DriveDisc::kNone);
}

TEST(disc_without_dvd_video_is_not_an_xbox_disc) {
  // A small data CD or DVD: no VIDEO_TS.
  OpticalVolume data = XboxDisc();
  data.has_video_ts = false;
  CHECK(ClassifyOpticalVolume(data) == DriveDisc::kNone);
}

TEST(disc_of_unknown_size_says_nothing) {
  CHECK(ClassifyOpticalVolume(XboxDisc(0)) == DriveDisc::kNone);
}

TEST(disc_with_readable_game_files_is_not_refused) {
  // A flashed drive or a burned copy: the game's files show, so it isn't the unreadable case.
  OpticalVolume readable = XboxDisc(7800ull << 20);
  readable.has_default_xex = true;
  CHECK(ClassifyOpticalVolume(readable) == DriveDisc::kGameFiles);
  readable.total_bytes = 300ull << 20;  // Even when small and with a video folder.
  CHECK(ClassifyOpticalVolume(readable) == DriveDisc::kGameFiles);
}

TEST(disc_found_among_several_drives) {
  OpticalVolume film = XboxDisc(4500ull << 20);
  film.root = "D:\\";
  OpticalVolume xbox = XboxDisc();
  xbox.root = "E:\\";
  const std::optional<DiscInDrive> found = FindUnreadableXboxDisc({film, xbox});
  CHECK(found.has_value());
  CHECK(found && found->root == fs::path("E:\\"));
  CHECK(!FindUnreadableXboxDisc({film}).has_value());
  // A drive whose game files are readable isn't the "can't read it" case.
  OpticalVolume readable = XboxDisc(7800ull << 20);
  readable.has_default_xex = true;
  CHECK(!FindUnreadableXboxDisc({readable}).has_value());
  CHECK(!FindUnreadableXboxDisc({}).has_value());
}

TEST(disc_message_names_the_drive_in_plain_words) {
  const DiscInDrive disc{fs::path("E:\\"), DriveDisc::kXbox360VideoOnly};
  const std::string headline = UnreadableDiscHeadline(disc);
#ifdef _WIN32
  CHECK(headline.find("drive E:") != std::string::npos);
#endif
  CHECK(headline.find("Xbox 360") != std::string::npos);
  CHECK(UnreadableDiscDetail().find(".iso") != std::string::npos);
  CHECK(UnreadableDiscDetail().find("How do I get my game file?") != std::string::npos);
}

TEST(disc_layout_read_from_the_volume) {
  // Synthetic layouts standing in for what Windows mounts: the reader sees the folders.
  const fs::path xbox = test::TempDir("disc_xbox");
  fs::create_directories(xbox / "VIDEO_TS");
  test::WriteBytes(xbox / "VIDEO_TS" / "VIDEO_TS.IFO", std::vector<uint8_t>(2048, 0));
  fs::create_directories(xbox / "AUDIO_TS");
  OpticalVolume read = ReadOpticalVolume(xbox);
  CHECK(read.has_video_ts);
  CHECK(!read.has_default_xex);
  CHECK(read.total_bytes > 0);  // The temp folder's disk: what fs::space says about the volume.

  const fs::path game = test::TempDir("disc_game");
  test::WriteBytes(game / "default.xex", std::vector<uint8_t>(4096, 1));
  read = ReadOpticalVolume(game);
  CHECK(!read.has_video_ts);
  CHECK(read.has_default_xex);

  const fs::path data = test::TempDir("disc_data");
  test::WriteBytes(data / "readme.txt", std::vector<uint8_t>(10, 'a'));
  read = ReadOpticalVolume(data);
  CHECK(!read.has_video_ts && !read.has_default_xex);
  // A VIDEO_TS *file* isn't a DVD-Video layout.
  test::WriteBytes(data / "VIDEO_TS", std::vector<uint8_t>(10, 'a'));
  CHECK(!ReadOpticalVolume(data).has_video_ts);
}
