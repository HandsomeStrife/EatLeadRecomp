// eatlead launcher tests - playtest helpers: finding the game, preflight rules, problem reports

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <map>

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

namespace {

/** Every file in a zip, by name. */
std::map<std::string, std::string> ReadZip(const fs::path& path) {
  std::map<std::string, std::string> files;
  mz_zip_archive zip{};
  if (!mz_zip_reader_init_file(&zip, PathToUtf8(path).c_str(), 0)) return files;
  for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
    mz_zip_archive_file_stat stat;
    mz_zip_reader_file_stat(&zip, i, &stat);
    size_t size = 0;
    void* data = mz_zip_reader_extract_to_heap(&zip, i, &size, 0);
    files[stat.m_filename] = data ? std::string(static_cast<char*>(data), size) : std::string();
    mz_free(data);
  }
  mz_zip_reader_end(&zip);
  return files;
}

std::string HomeText() {
  const char* home = std::getenv("HOME");
  return home ? home : "/home/tester";
}

LauncherPaths ReportPaths(const fs::path& root) {
  LauncherPaths paths;
  paths.exe_dir = root / "program";
  paths.config_root = root / "config";
  paths.local_root = root / "local";
  return paths;
}

}  // namespace

TEST(report_zip_contents) {
  const fs::path root = test::TempDir("report");
  const LauncherPaths paths = ReportPaths(root);
  const std::string home_text = HomeText();
  test::WriteBytes(paths.config_root / "eatlead.toml", {'a', '=', '1', '\n'});
  const std::string record = "game_path = '" + home_text + "/Games/Eat Lead'\n";
  test::WriteBytes(paths.InstallRecord(), {record.begin(), record.end()});
  for (int i = 0; i < 5; ++i) {
    test::WriteBytes(paths.LogRoot() / std::format("eatlead_00{}.log", i), {'l', 'o', 'g', static_cast<uint8_t>('0' + i)});
  }
  // Only logs: not an icon made from the disc, or anything else that lands in the logs folder, even
  // when it is newer than every log.
  // Their times are set: files written in one go can share a timestamp, and a tie would hide them.
  const auto newest = fs::file_time_type::clock::now();
  for (int i = 0; i < 5; ++i) {
    fs::last_write_time(paths.LogRoot() / std::format("eatlead_00{}.log", i), newest - std::chrono::hours(10 - i));
  }
  for (const char* name : {"title.ico", "notes.txt", "eatlead.log.bak"}) {
    test::WriteBytes(paths.LogRoot() / name, {'I', 'C', 'O'});
    fs::last_write_time(paths.LogRoot() / name, newest);
  }
  ReportContext context{paths, "0.1.0-playtest.1", "copy, health 0", "It crashed on level 2"};
  SystemInfo system;
  system.os = "TestOS";
  auto zip_path = WriteProblemReport(context, system, root / "Desktop");
  CHECK(zip_path.has_value());
  if (!zip_path) return;
  const auto files = ReadZip(*zip_path);
  std::string everything;
  for (const auto& [name, text] : files) everything += text;
  CHECK(files.contains("system.txt"));
  CHECK(files.contains("install.toml"));
  CHECK(std::ranges::count_if(files, [](const auto& f) { return f.first.starts_with("logs/"); }) == 3);
  CHECK(std::ranges::all_of(files, [](const auto& f) { return !f.first.starts_with("logs/") || f.first.ends_with(".log"); }));
  CHECK(everything.find("ICO") == std::string::npos);
  CHECK(files.contains("what-happened.txt"));
  CHECK(everything.find("It crashed on level 2") != std::string::npos);
  CHECK(everything.find(home_text) == std::string::npos);  // The home folder never appears.
}

TEST(report_description_goes_in_as_typed) {
  const fs::path root = test::TempDir("report-description");
  const LauncherPaths paths = ReportPaths(root);
  const std::string home_text = HomeText();
  test::WriteBytes(paths.LogRoot() / "eatlead.log", {'l', 'o', 'g'});
  const std::string log = "opened " + home_text + "/x\n";
  test::WriteBytes(paths.LogRoot() / "eatlead.log", {log.begin(), log.end()});
  // Spaces, blank lines, no final newline, accents, and the tester's own home folder: theirs to send.
  const std::string typed = "  Froze at the docks.\r\n\nSaved in " + home_text + "/Saves, café ü\t";
  ReportContext context{paths, "0.1.0", "copy, health 0", typed};
  auto zip_path = WriteProblemReport(context, SystemInfo{}, root / "Desktop");
  CHECK(zip_path.has_value());
  if (!zip_path) return;
  const auto files = ReadZip(*zip_path);
  CHECK(files.contains("what-happened.txt"));
  if (!files.contains("what-happened.txt")) return;
  CHECK(files.at("what-happened.txt") == typed);  // Byte for byte: not scrubbed, trimmed or rewrapped.
  // Everything the program collects is still scrubbed, and system.txt points at the file instead of
  // holding a scrubbed copy.
  CHECK(files.at("system.txt").find("Froze") == std::string::npos);
  CHECK(files.at("system.txt").find("see what-happened.txt") != std::string::npos);
  CHECK(files.contains("logs/eatlead.log"));
  CHECK(files.at("logs/eatlead.log").find(home_text) == std::string::npos);
}

TEST(report_without_description_has_no_description_file) {
  const fs::path root = test::TempDir("report-empty");
  ReportContext context{ReportPaths(root), "0.1.0", "copy, health 0", ""};
  auto zip_path = WriteProblemReport(context, SystemInfo{}, root / "Desktop");
  CHECK(zip_path.has_value());
  if (!zip_path) return;
  const auto files = ReadZip(*zip_path);
  CHECK(!files.contains("what-happened.txt"));
  CHECK(files.at("system.txt").find("What happened: nothing typed") != std::string::npos);
}

TEST(report_reads_the_log_folder_it_is_given) {
  // The game can log somewhere else (--app.log_root): its own log must still go in.
  const fs::path root = test::TempDir("report-logs");
  ReportContext context{ReportPaths(root), "0.1.0", "copy, health 0", ""};
  test::WriteBytes(context.paths.LogRoot() / "old.log", {'o', 'l', 'd'});
  context.log_folder = root / "elsewhere" / "logs";
  test::WriteBytes(context.log_folder / "this-run.log", {'n', 'o', 'w'});
  auto zip_path = WriteProblemReport(context, SystemInfo{}, root / "Desktop");
  CHECK(zip_path.has_value());
  if (!zip_path) return;
  const auto files = ReadZip(*zip_path);
  CHECK(files.contains("logs/this-run.log"));
  CHECK(!files.contains("logs/old.log"));
  // The fallback folder sits next to the logs the program writes, with or without a final slash.
  CHECK(ReportFallbackFolder(context) == root / "elsewhere" / "reports");
  context.log_folder = PathFromUtf8(PathToUtf8(root / "elsewhere" / "logs") + "/");
  CHECK(ReportFallbackFolder(context) == root / "elsewhere" / "reports");
  context.log_folder.clear();
  CHECK(ReportFallbackFolder(context) == root / "local" / "reports");
}

TEST(report_falls_back_when_the_desktop_fails) {
  const fs::path root = test::TempDir("report-fallback");
  ReportContext context{ReportPaths(root), "0.1.0", "copy, health 0", "typed"};
  // A "Desktop" that can't be a folder: a file is in the way.
  test::WriteBytes(root / "blocker", {'x'});
  const fs::path desktop = root / "blocker" / "Desktop";
  const fs::path fallback = ReportFallbackFolder(context);
  auto written = WriteProblemReportToFirst(context, SystemInfo{}, {desktop, fallback});
  CHECK(written.has_value());
  if (!written) return;
  CHECK(written->parent_path() == fallback);
  CHECK(ReadZip(*written).contains("what-happened.txt"));
  // Both unusable: an error naming both, no exception, nothing left behind.
  test::WriteBytes(root / "blocker2", {'x'});
  auto failed = WriteProblemReportToFirst(context, SystemInfo{}, {desktop, root / "blocker2" / "reports"});
  CHECK(!failed.has_value());
  if (failed) return;
  CHECK(failed.error().find("blocker" + std::string(1, fs::path::preferred_separator) + "Desktop") != std::string::npos);
  CHECK(failed.error().find("blocker2") != std::string::npos);
  // A Desktop that is a file itself.
  auto into_file = WriteProblemReport(context, SystemInfo{}, root / "blocker");
  CHECK(!into_file.has_value());
}

TEST(reports_in_the_same_second_get_their_own_names) {
  // A slow save and a second one, or a double click: never one file for two reports.
  const fs::path root = test::TempDir("report-names");
  std::vector<fs::path> written;
  for (int i = 0; i < 3; ++i) {
    ReportContext context{ReportPaths(root), "0.1.0", "copy, health 0", std::format("report {}", i)};
    auto zip_path = WriteProblemReport(context, SystemInfo{}, root / "Desktop");
    CHECK(zip_path.has_value());
    if (zip_path) written.push_back(*zip_path);
  }
  CHECK(written.size() == 3);
  if (written.size() != 3) return;
  CHECK(written[0] != written[1] && written[1] != written[2] && written[0] != written[2]);
  for (int i = 0; i < 3; ++i) {
    const auto files = ReadZip(written[i]);
    CHECK(files.contains("what-happened.txt") && files.at("what-happened.txt") == std::format("report {}", i));
  }
  // A name taken by something else (here a folder) is skipped, not overwritten or failed on.
  const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
  for (int s = 0; s < 3; ++s) {
    const std::string stem = std::format("EatLead-problem-report-{:%Y%m%d-%H%M%S}", now + std::chrono::seconds(s));
    fs::create_directories(root / "Taken" / (stem + ".zip"));
  }
  ReportContext context{ReportPaths(root), "0.1.0", "copy, health 0", "taken"};
  auto zip_path = WriteProblemReport(context, SystemInfo{}, root / "Taken");
  CHECK(zip_path.has_value());
  if (zip_path) {
    CHECK(zip_path->filename().string().ends_with("-2.zip"));
  }
}
