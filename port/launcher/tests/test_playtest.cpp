// eatlead launcher tests - playtest helpers: finding the game, preflight rules, problem reports

#include <algorithm>
#include <cstdlib>

#include "core/game_finder.h"
#include "core/preflight.h"
#include "core/report.h"
#include "fixtures.h"
#include "miniz.h"

using namespace eatlead::launcher;

TEST(finder_picks_the_right_iso) {
  const auto files = test::FakeGame();
  const auto manifest = test::ManifestFor(files);
  const fs::path root = test::TempDir("finder");
  // Downloads has a different game and junk; Documents/Games has ours, one level down.
  test::WriteBytes(root / "Downloads" / "other.iso", test::BuildXiso({{"default.xex", test::FakeXex(0x4D5307E6, 4096)}}));
  test::WriteBytes(root / "Downloads" / "notes.txt", test::Pattern(10, 1));
  test::WriteBytes(root / "Documents" / "Games" / "Eat Lead (USA).ISO", test::BuildXiso(files));
  test::WriteBytes(root / "Documents" / ".hidden" / "eatlead.iso", test::BuildXiso(files));
  const std::vector<fs::path> folders = {root / "Downloads", root / "Desktop", root / "Documents"};
  const auto candidates = FindDiscImages(folders, 2, 0);
  CHECK_EQ(candidates.size(), size_t(2));  // The hidden folder is skipped; case of .ISO ignored.
  const auto found = FindGame(candidates, manifest);
  CHECK(found && found->filename() == "Eat Lead (USA).ISO");
  // Too deep, too small, or cancelled: nothing.
  CHECK(FindDiscImages(folders, 0, 0).size() == 1);
  CHECK(FindDiscImages(folders, 2, 1ull << 30).empty());
  std::atomic<bool> cancel{true};
  CHECK(!FindGame(candidates, manifest, &cancel));
}

TEST(preflight_rules) {
  SystemInfo info;
  info.os = "Windows 10 (build 17763)";
  info.os_supported = false;
  info.gpus_checked = true;
  auto issues = Preflight(info);
  CHECK(issues.size() == 2);  // Old Windows, and no usable graphics card.
  CHECK(issues[0].severity == Severity::kBlocking);

  info.os_supported = true;
  info.gpus = {{"Microsoft Basic Render Driver", 0x1414, 0, 0, true, true}};
  issues = Preflight(info);
  CHECK(issues.size() == 1 && issues[0].headline.find("driver isn't installed") != std::string::npos);

  // NVIDIA 32.0.15.6094 is 560.94: fine. 30.0.14.7141 is 471.41: out of date.
  const auto packed = [](uint64_t a, uint64_t b, uint64_t c, uint64_t d) { return a << 48 | b << 32 | c << 16 | d; };
  GpuInfo nvidia{"NVIDIA GeForce RTX 4070 SUPER", 0x10DE, packed(32, 0, 15, 6094), 12ull << 30, true, false};
  CHECK_EQ(nvidia.DriverText(), std::string("560.94"));
  info.gpus = {nvidia};
  CHECK(Preflight(info).empty());
  nvidia.driver_version = packed(30, 0, 14, 7141);
  CHECK_EQ(nvidia.DriverText(), std::string("471.41"));
  info.gpus = {nvidia};
  issues = Preflight(info);
  CHECK(issues.size() == 1 && issues[0].severity == Severity::kWarning);
  CHECK(issues.size() == 1 && issues[0].link.find("nvidia.com") != std::string::npos);
  // The best D3D12 card is judged, not the integrated one.
  GpuInfo old_intel{"Intel UHD", 0x8086, packed(27, 20, 100, 9000), 128ull << 20, true, false};
  nvidia.driver_version = packed(32, 0, 15, 6094);
  info.gpus = {old_intel, nvidia};
  CHECK(Preflight(info).empty());
  // Not probed (Linux): no verdict.
  SystemInfo linux_info;
  CHECK(Preflight(linux_info).empty());
}

TEST(report_scrubs_personal_details) {
  const std::vector<std::pair<std::string, std::string>> personal = {
      {"C:\\Users\\Dan Smith", "<home>"}, {"C:/Users/Dan Smith", "<home>"}, {"Dan Smith", "<user>"},
      {"GAMING-PC", "<pc>"}};
  const std::string scrubbed = ScrubPersonal(
      "game_path = 'C:\\Users\\Dan Smith\\Games\\Eat Lead'\n"
      "log: c:/users/dan smith/AppData/Local/x\n"
      "other profile: D:\\Users\\alice\\Downloads\\eat.iso and /home/bob/x\n"
      "host GAMING-PC, user dan smith\n"
      "public: C:\\Users\\Public\\x\n",
      personal);
  CHECK(scrubbed.find("Dan") == std::string::npos);
  CHECK(scrubbed.find("dan") == std::string::npos);
  CHECK(scrubbed.find("alice") == std::string::npos);
  CHECK(scrubbed.find("bob") == std::string::npos);
  CHECK(scrubbed.find("GAMING") == std::string::npos);
  CHECK(scrubbed.find("<home>\\Games\\Eat Lead") != std::string::npos);
  CHECK(scrubbed.find("Users\\Public") != std::string::npos);
}

TEST(report_zip_contents) {
  const fs::path root = test::TempDir("report");
  LauncherPaths paths;
  paths.exe_dir = root / "program";
  paths.config_root = root / "config";
  paths.local_root = root / "local";
  const char* home = std::getenv("HOME");
  const std::string home_text = home ? home : "/home/tester";
  test::WriteBytes(paths.config_root / "eatlead.toml", {'a', '=', '1', '\n'});
  const std::string record = "game_path = '" + home_text + "/Games/Eat Lead'\n";
  test::WriteBytes(paths.InstallRecord(), {record.begin(), record.end()});
  for (int i = 0; i < 5; ++i) {
    test::WriteBytes(paths.LogRoot() / std::format("eatlead_00{}.log", i), {'l', 'o', 'g', static_cast<uint8_t>('0' + i)});
  }
  ReportContext context{paths, "0.1.0-playtest.1", "copy, health 0", "It crashed on level 2"};
  SystemInfo system;
  system.os = "TestOS";
  auto zip_path = WriteProblemReport(context, system, root / "Desktop");
  CHECK(zip_path.has_value());
  if (!zip_path) return;
  mz_zip_archive zip{};
  CHECK(mz_zip_reader_init_file(&zip, PathToUtf8(*zip_path).c_str(), 0));
  std::vector<std::string> names;
  std::string everything;
  for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
    mz_zip_archive_file_stat stat;
    mz_zip_reader_file_stat(&zip, i, &stat);
    names.emplace_back(stat.m_filename);
    size_t size = 0;
    void* data = mz_zip_reader_extract_to_heap(&zip, i, &size, 0);
    everything.append(static_cast<char*>(data), size);
    mz_free(data);
  }
  mz_zip_reader_end(&zip);
  CHECK(std::ranges::find(names, "system.txt") != names.end());
  CHECK(std::ranges::find(names, "install.toml") != names.end());
  CHECK(std::count_if(names.begin(), names.end(), [](const std::string& n) { return n.starts_with("logs/"); }) == 3);
  CHECK(everything.find("It crashed on level 2") != std::string::npos);
  CHECK(everything.find(home_text) == std::string::npos);  // The home folder never appears.
}
