// eatlead launcher tests - the disc icon: the .ico wrapper, writing title.ico, the shortcut guard,
// and title.ico staying out of problem reports. The PNGs here are made up; no game data is used.

#include <algorithm>
#include <chrono>
#include <string>

#include "core/report.h"
#include "core/shortcut_icon.h"
#include "core/title_icon.h"
#include "fixtures.h"
#include "miniz.h"

using namespace eatlead::launcher;

namespace {

void PutBe32(std::vector<uint8_t>& out, uint32_t value) {
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(value >> shift));
}

/** A PNG head: the signature, an IHDR chunk for width x height, then filler bytes. */
std::vector<uint8_t> FakePng(uint32_t width, uint32_t height, size_t filler = 40) {
  std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  PutBe32(png, 13);
  png.insert(png.end(), {'I', 'H', 'D', 'R'});
  PutBe32(png, width);
  PutBe32(png, height);
  png.insert(png.end(), {8, 6, 0, 0, 0});  // 8-bit RGBA.
  PutBe32(png, 0);                         // CRC: not checked here.
  const std::vector<uint8_t> rest = test::Pattern(filler, width * 31 + height);
  png.insert(png.end(), rest.begin(), rest.end());
  return png;
}

uint32_t Le32(const std::vector<uint8_t>& bytes, size_t at) {
  return bytes[at] | (bytes[at + 1] << 8) | (bytes[at + 2] << 16) | (uint32_t(bytes[at + 3]) << 24);
}

// Where a per-user install puts things (setup.iss), written the way Windows reports them.
const fs::path kExe = "C:\\Users\\Dan\\AppData\\Local\\Programs\\EatLeadRecomp\\eatlead.exe";
const fs::path kIcon = "C:\\Users\\Dan\\AppData\\Local\\EatLeadRecomp\\title.ico";

ShortcutChange Decide(const fs::path& target, const fs::path& icon, int index, bool on,
                      const fs::path& title_icon = kIcon) {
  return DecideShortcutChange(ShortcutState{target, icon, index}, kExe, title_icon, on);
}

}  // namespace

TEST(ico_wraps_one_png) {
  const std::vector<uint8_t> png = FakePng(64, 64);
  const auto ico = WrapPngAsIco(png);
  CHECK(ico.has_value());
  if (!ico) return;
  CHECK_EQ(ico->size(), 22 + png.size());
  // ICONDIR: reserved 0, type 1 (icon), one image.
  CHECK((std::vector<uint8_t>(ico->begin(), ico->begin() + 6) == std::vector<uint8_t>{0, 0, 1, 0, 1, 0}));
  // ICONDIRENTRY: 64 x 64, no palette, reserved, 1 plane, 32 bpp, the PNG's size, at offset 22.
  CHECK_EQ((*ico)[6], uint8_t(64));
  CHECK_EQ((*ico)[7], uint8_t(64));
  CHECK_EQ((*ico)[8], uint8_t(0));
  CHECK_EQ((*ico)[9], uint8_t(0));
  CHECK_EQ((*ico)[10] | ((*ico)[11] << 8), 1);
  CHECK_EQ((*ico)[12] | ((*ico)[13] << 8), 32);
  CHECK_EQ(Le32(*ico, 14), uint32_t(png.size()));
  CHECK_EQ(Le32(*ico, 18), uint32_t(22));
  CHECK(std::equal(png.begin(), png.end(), ico->begin() + 22));
}

TEST(ico_sizes) {
  // 256 is written as 0; anything smaller as itself, width and height apart.
  auto ico = WrapPngAsIco(FakePng(256, 256));
  CHECK(ico && (*ico)[6] == 0 && (*ico)[7] == 0);
  ico = WrapPngAsIco(FakePng(255, 1));
  CHECK(ico && (*ico)[6] == 255 && (*ico)[7] == 1);
  ico = WrapPngAsIco(FakePng(48, 32));
  CHECK(ico && (*ico)[6] == 48 && (*ico)[7] == 32);
  const auto size = ReadPngSize(FakePng(300, 20));
  CHECK(size && size->width == 300 && size->height == 20);
}

TEST(ico_refuses_what_it_cannot_hold) {
  CHECK(!WrapPngAsIco({}));
  CHECK(!WrapPngAsIco(FakePng(257, 64)));  // An entry can't say more than 256.
  CHECK(!WrapPngAsIco(FakePng(64, 257)));
  CHECK(!WrapPngAsIco(FakePng(0, 64)));
  CHECK(!WrapPngAsIco(FakePng(64, 0)));
  CHECK(!WrapPngAsIco(FakePng(64, 64, (1u << 20) + 1)));  // Over 1 MB.
  CHECK(WrapPngAsIco(FakePng(64, 64, (1u << 20) - 64)).has_value());
  std::vector<uint8_t> png = FakePng(64, 64);
  CHECK(!WrapPngAsIco(std::vector<uint8_t>(png.begin(), png.begin() + 28)));  // Cut inside IHDR.
  CHECK(WrapPngAsIco(std::vector<uint8_t>(png.begin(), png.begin() + 29)).has_value());
  auto broken = png;
  broken[0] = 'B';  // Not the signature (a BMP, say).
  CHECK(!WrapPngAsIco(broken));
  broken = png;
  broken[7] = 0;  // The signature's last byte.
  CHECK(!WrapPngAsIco(broken));
  broken = png;
  broken[11] = 12;  // IHDR's length must be 13.
  CHECK(!WrapPngAsIco(broken));
  broken = png;
  broken[12] = 'i';  // The first chunk must be IHDR.
  CHECK(!WrapPngAsIco(broken));
}

TEST(ico_written_only_when_missing_or_different) {
  const fs::path root = test::TempDir("title_icon");
  const fs::path path = root / "local" / "title.ico";
  const auto first = *WrapPngAsIco(FakePng(64, 64));
  CHECK(WriteIconIfChanged(path, first) == IconWrite::kWritten);  // The folder is made too.
  CHECK(test::ReadBytes(path) == first);
  // The same bytes again: the file isn't touched (its time stays where we put it).
  const auto old_time = fs::file_time_type::clock::now() - std::chrono::hours(48);
  fs::last_write_time(path, old_time);
  CHECK(WriteIconIfChanged(path, first) == IconWrite::kUnchanged);
  CHECK(fs::last_write_time(path) == old_time);
  CHECK(!fs::exists(fs::path(path).concat(".tmp")));
  // Another disc's image (or a damaged file): written again.
  const auto second = *WrapPngAsIco(FakePng(32, 32));
  CHECK(WriteIconIfChanged(path, second) == IconWrite::kWritten);
  CHECK(test::ReadBytes(path) == second);
  test::WriteBytes(path, {1, 2, 3});
  CHECK(WriteIconIfChanged(path, second) == IconWrite::kWritten);
  CHECK(test::ReadBytes(path) == second);
  // Nowhere to write: an error, with the reason.
  std::string error;
  CHECK(WriteIconIfChanged({}, second, &error) == IconWrite::kFailed);
  CHECK(!error.empty());
  error.clear();
  test::WriteBytes(root / "a-file", {1});
  CHECK(WriteIconIfChanged(root / "a-file" / "title.ico", second, &error) == IconWrite::kFailed);
  CHECK(!error.empty());
  CHECK(WriteIconIfChanged(root / "empty.ico", {}) == IconWrite::kFailed);
}

TEST(title_icon_path) {
  LauncherPaths paths;
  paths.config_root = "/c";
  paths.local_root = "/l";
  CHECK(TitleIconPath(paths) == fs::path("/l") / "title.ico");
  paths.portable = true;  // A folder people zip up and pass around: no file.
  CHECK(TitleIconPath(paths).empty());
  paths.portable = false;
  paths.local_root.clear();
  CHECK(TitleIconPath(paths).empty());
}

TEST(shortcut_target_guard) {
  CHECK(ShortcutTargetsExe(kExe, kExe));
  // As Windows compares: ASCII case, either slash, "." and "..", the long-path prefix.
  CHECK(ShortcutTargetsExe("c:\\users\\dan\\appdata\\local\\programs\\eatleadrecomp\\EATLEAD.EXE", kExe));
  CHECK(ShortcutTargetsExe("C:/Users/Dan/AppData/Local/Programs/EatLeadRecomp/eatlead.exe", kExe));
  CHECK(ShortcutTargetsExe("C:\\Users\\Dan\\AppData\\Local\\Programs\\EatLeadRecomp\\.\\x\\..\\eatlead.exe", kExe));
  CHECK(ShortcutTargetsExe("\\\\?\\C:\\Users\\Dan\\AppData\\Local\\Programs\\EatLeadRecomp\\eatlead.exe", kExe));
  CHECK(ShortcutTargetsExe(kExe, "C:/USERS/DAN/AppData/Local/Programs/EatLeadRecomp/eatlead.exe"));
  // Not ours: another copy of the game, another program, the folder, a near name.
  CHECK(!ShortcutTargetsExe("D:\\Games\\EatLeadRecomp\\eatlead.exe", kExe));
  CHECK(!ShortcutTargetsExe("C:\\Users\\Dan\\AppData\\Local\\Programs\\EatLeadRecomp\\eatlead.exe.bak", kExe));
  CHECK(!ShortcutTargetsExe("C:\\Users\\Dan\\AppData\\Local\\Programs\\EatLeadRecomp", kExe));
  CHECK(!ShortcutTargetsExe("C:\\Users\\Dan\\AppData\\Local\\Programs\\EatLeadRecomp\\xeatlead.exe", kExe));
  CHECK(!ShortcutTargetsExe("C:\\Windows\\notepad.exe", kExe));
  CHECK(!ShortcutTargetsExe("eatlead.exe", kExe));
  // A letter outside ASCII that differs only in case is not folded: left alone, the safe side.
  CHECK(!ShortcutTargetsExe("C:\\Users\\Dän\\x\\eatlead.exe", "C:\\Users\\DÄn\\x\\eatlead.exe"));
  CHECK(ShortcutTargetsExe("C:\\Users\\Dän\\x\\eatlead.exe", "C:\\Users\\Dän\\x\\eatlead.exe"));
  // Nothing known never matches, even nothing.
  CHECK(!ShortcutTargetsExe("", kExe));
  CHECK(!ShortcutTargetsExe(kExe, ""));
  CHECK(!ShortcutTargetsExe("", ""));
}

TEST(shortcut_change_with_disc_icon_on) {
  const fs::path mine = "C:\\Users\\Dan\\Pictures\\my.ico";
  // The installer's shortcut (no icon of its own), or one "off" put back: the disc icon.
  CHECK(Decide(kExe, "", 0, true) == ShortcutChange::kSetTitleIcon);
  CHECK(Decide(kExe, kExe, 0, true) == ShortcutChange::kSetTitleIcon);
  CHECK(Decide(kExe, "c:/users/dan/appdata/local/programs/eatleadrecomp/eatlead.exe", 0, true) ==
        ShortcutChange::kSetTitleIcon);
  // Already right: left alone, so a start doesn't rewrite it.
  CHECK(Decide(kExe, kIcon, 0, true) == ShortcutChange::kLeave);
  CHECK(Decide(kExe, "c:/users/dan/appdata/local/eatleadrecomp/TITLE.ICO", 0, true) == ShortcutChange::kLeave);
  CHECK(Decide(kExe, kIcon, 2, true) == ShortcutChange::kSetTitleIcon);
  // An icon the player chose stays.
  CHECK(Decide(kExe, mine, 0, true) == ShortcutChange::kLeave);
  CHECK(Decide(kExe, kExe, 1, true) == ShortcutChange::kLeave);
  // Not this exe: never touched.
  CHECK(Decide("D:\\Games\\EatLeadRecomp\\eatlead.exe", "", 0, true) == ShortcutChange::kLeave);
  CHECK(Decide("", "", 0, true) == ShortcutChange::kLeave);
  // No title.ico (portable mode): nothing to point at.
  CHECK(Decide(kExe, "", 0, true, {}) == ShortcutChange::kLeave);
}

TEST(shortcut_change_with_disc_icon_off) {
  const fs::path mine = "C:\\Users\\Dan\\Pictures\\my.ico";
  // On title.ico: back to eatlead.exe,0.
  CHECK(Decide(kExe, kIcon, 0, false) == ShortcutChange::kRestoreExeIcon);
  CHECK(Decide(kExe, "C:/users/dan/appdata/local/eatleadrecomp/title.ico", 3, false) ==
        ShortcutChange::kRestoreExeIcon);
  // Anything else stays as it is: the game never changed it, or the player did.
  CHECK(Decide(kExe, "", 0, false) == ShortcutChange::kLeave);
  CHECK(Decide(kExe, kExe, 0, false) == ShortcutChange::kLeave);
  CHECK(Decide(kExe, mine, 0, false) == ShortcutChange::kLeave);
  // The guard holds this way too: a shortcut for something else is never touched.
  CHECK(Decide("D:\\Games\\EatLeadRecomp\\eatlead.exe", kIcon, 0, false) == ShortcutChange::kLeave);
  CHECK(Decide("C:\\Windows\\notepad.exe", kIcon, 0, false) == ShortcutChange::kLeave);
  CHECK(Decide(kExe, kIcon, 0, false, {}) == ShortcutChange::kLeave);
}

TEST(report_leaves_out_title_icon) {
  // title.ico is the publisher's artwork from the player's disc: never in a problem report, wherever
  // it sits.
  const fs::path root = test::TempDir("report_icon");
  LauncherPaths paths;
  paths.exe_dir = root / "program";
  paths.config_root = root / "config";
  paths.local_root = root / "local";
  const std::string marker = "DISC-ICON-BYTES";
  std::vector<uint8_t> ico = *WrapPngAsIco(FakePng(64, 64));
  ico.insert(ico.end(), marker.begin(), marker.end());
  for (const fs::path& folder : {paths.local_root, paths.LogRoot(), paths.config_root, paths.exe_dir}) {
    test::WriteBytes(folder / "title.ico", ico);
  }
  test::WriteBytes(paths.LogRoot() / "eatlead_001.log", {'l', 'o', 'g'});
  test::WriteBytes(paths.config_root / "eatlead.toml", {'a', '=', '1', '\n'});
  ReportContext context{paths, "0.1.0-playtest.1", "copy, health 0", "icon test"};
  auto zip_path = WriteProblemReport(context, SystemInfo{}, root / "Desktop");
  CHECK(zip_path.has_value());
  if (!zip_path) return;
  mz_zip_archive zip{};
  CHECK(mz_zip_reader_init_file(&zip, PathToUtf8(*zip_path).c_str(), 0));
  std::string everything;
  bool any_ico = false;
  for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
    mz_zip_archive_file_stat stat;
    mz_zip_reader_file_stat(&zip, i, &stat);
    any_ico = any_ico || std::string(stat.m_filename).find(".ico") != std::string::npos;
    size_t size = 0;
    void* data = mz_zip_reader_extract_to_heap(&zip, i, &size, 0);
    everything.append(static_cast<char*>(data), size);
    mz_free(data);
  }
  mz_zip_reader_end(&zip);
  CHECK(everything.find("log") != std::string::npos);  // The report did collect the logs.
  CHECK(!any_ico);
  CHECK(everything.find(marker) == std::string::npos);
}
