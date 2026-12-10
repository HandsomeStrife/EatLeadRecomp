// eatlead launcher tests - the wizard flow, driven the way the dialog drives it

#include <atomic>
#include <chrono>
#include <thread>

#include "core/wizard_model.h"
#include "fixtures.h"
#include "wizard_util.h"

using namespace eatlead::launcher;

namespace {

struct World {
  test::FileMap files = test::FakeGame();
  DiscManifest manifest = test::ManifestFor(files);
  LauncherPaths paths;
  fs::path image;
  fs::path folder;
};

World MakeWorld(const std::string& name) {
  World w;
  const fs::path root = test::TempDir("wizard_" + name);
  w.paths.exe_dir = root / "program";
  w.paths.config_root = root / "config";
  w.paths.local_root = root / "local";
  fs::create_directories(w.paths.exe_dir);
  w.image = root / "downloads" / "Eat Lead.iso";
  test::WriteBytes(w.image, test::BuildXiso(w.files, 0x20600));
  w.folder = root / "extracted";
  for (const auto& [path, data] : w.files) test::WriteBytes(w.folder / path, data);
  return w;
}

/** Ticks until the page leaves `from`, with a timeout. */
void TickWhile(WizardModel& wizard, WizardPage from) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (wizard.Page() == from && std::chrono::steady_clock::now() < deadline) {
    wizard.Tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

}  // namespace

TEST(wizard_installs_from_an_image) {
  World w = MakeWorld("image");
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  CHECK(wizard.Page() == WizardPage::kWelcome);
  wizard.PickSource(w.image);
  CHECK(wizard.Page() == WizardPage::kChecking);
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Page() == WizardPage::kOptions);
  CHECK(wizard.Choice() == InstallChoice::kCopy);
  CHECK(wizard.EffectiveTarget() == w.paths.exe_dir / "game");
  CHECK(wizard.TargetProblem().empty());
  CHECK(wizard.Space().known && wizard.Space().enough);
  CHECK(wizard.CanStart());
  test::PressInstall(wizard);
  CHECK(wizard.Page() == WizardPage::kInstalling);
  CHECK(fs::exists(w.paths.InstallRecord()));  // Recorded before copying, for crash resume.
  TickWhile(wizard, WizardPage::kInstalling);
  CHECK(wizard.Page() == WizardPage::kDone);
  wizard.SetCheckForUpdates(false);
  CHECK(wizard.Finish().empty());
  CHECK(wizard.Finished());

  auto record = InstallRecord::Load(w.paths.InstallRecord());
  CHECK(record && record->kind == InstallKind::kCopy);
  CHECK(CheckInstall(record ? std::optional(*record) : std::nullopt, w.manifest).health ==
        InstallHealth::kOk);
}

TEST(wizard_rejects_a_wrong_pick_and_explains) {
  World w = MakeWorld("reject");
  const fs::path ps3 = w.image.parent_path() / "ps3.iso";
  test::WriteBytes(ps3, test::BuildIso9660("PS3VOLUME"));
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.PickSource(ps3);
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Page() == WizardPage::kWelcome);
  CHECK(wizard.NoticeHeadline().find("PlayStation 3") != std::string::npos);
  // A good pick afterwards clears the notice and carries on.
  wizard.PickSource(w.image);
  CHECK(wizard.NoticeHeadline().empty());
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Page() == WizardPage::kOptions);
}

TEST(wizard_uses_a_folder_in_place) {
  World w = MakeWorld("folder");
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.PickSource(w.folder);
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Choice() == InstallChoice::kUseFolder);
  CHECK(wizard.Space().needed == 0);
  test::PressInstall(wizard);
  TickWhile(wizard, WizardPage::kInstalling);
  CHECK(wizard.Page() == WizardPage::kDone);
  CHECK(wizard.Finish().empty());
  CHECK(wizard.Record()->kind == InstallKind::kFolder);
  CHECK(!fs::exists(w.paths.exe_dir / "game"));  // Nothing copied.
  CHECK(!HasInstallMarker(w.folder));            // Nothing written into the player's folder.
}

TEST(wizard_plays_from_the_image_without_copying) {
  World w = MakeWorld("noncopy");
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.PickSource(w.image);
  TickWhile(wizard, WizardPage::kChecking);
  wizard.SetChoice(InstallChoice::kUseFolder);  // Not allowed for an image; ignored.
  CHECK(wizard.Choice() == InstallChoice::kCopy);
  wizard.SetChoice(InstallChoice::kUseImage);
  CHECK(wizard.Choice() == InstallChoice::kUseImage);
  test::PressInstall(wizard);
  TickWhile(wizard, WizardPage::kInstalling);
  CHECK(wizard.Page() == WizardPage::kDone);
  CHECK(wizard.Finish().empty());
  const auto& record = wizard.Record();
  CHECK(record->kind == InstallKind::kImage && record->stamp_size == fs::file_size(w.image));
  CHECK(CheckInstall(record, w.manifest).health == InstallHealth::kOk);
}

TEST(wizard_never_installs_into_a_folder_with_other_files) {
  World w = MakeWorld("busy");
  const fs::path documents = w.paths.exe_dir.parent_path() / "Documents";
  test::WriteBytes(documents / "taxes.xlsx", test::Pattern(10, 1));
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.PickSource(w.image);
  TickWhile(wizard, WizardPage::kChecking);
  wizard.SetTargetChoice(documents);
  CHECK(wizard.EffectiveTarget() == documents / "Eat Lead");
  CHECK(wizard.TargetProblem().empty());
  // ...but not when that folder already holds someone else's files.
  // (Picking a non-empty folder installs into a new "Eat Lead" folder inside it.)
  test::WriteBytes(documents / "Eat Lead" / "save.dat", test::Pattern(10, 2));
  // The UI's answer is cached for a couple of seconds, but Install always re-checks.
  wizard.SetTargetChoice(documents);
  test::PressInstall(wizard);
  CHECK(wizard.Page() == WizardPage::kOptions);
  CHECK(!fs::exists(documents / "Eat Lead" / "default.xex"));
  // Next to the ISO is fine (a subfolder is made).
  wizard.SetTargetChoice(w.image.parent_path());
  CHECK(wizard.TargetProblem().empty());

  // Copying an extracted folder into itself is refused.
  WizardModel from_folder(w.manifest, w.paths, std::nullopt, {});
  from_folder.PickSource(w.folder);
  TickWhile(from_folder, WizardPage::kChecking);
  from_folder.SetChoice(InstallChoice::kCopy);
  from_folder.SetTargetChoice(w.folder / "copy");
  CHECK(!from_folder.TargetProblem().empty());
}

TEST(wizard_resumes_after_a_crash) {
  World w = MakeWorld("crash");
  {
    WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
    wizard.PickSource(w.image);
    TickWhile(wizard, WizardPage::kChecking);
    test::PressInstall(wizard);
    TickWhile(wizard, WizardPage::kInstalling);
    CHECK(wizard.Page() == WizardPage::kDone);
    // The player quits before pressing Play; then the marker is lost as in a crash mid-copy.
  }
  const fs::path target = w.paths.exe_dir / "game";
  fs::remove(target / kMarkerName);
  const std::string journal = std::format("eatlead-install 1 {} x\n", w.manifest.Id());
  test::WriteBytes(target / kJournalName, {journal.begin(), journal.end()});

  auto record = InstallRecord::Load(w.paths.InstallRecord());
  CHECK(record.has_value());
  const HealthReport health = CheckInstall(*record, w.manifest);
  CHECK(health.health == InstallHealth::kIncomplete);
  WizardModel wizard(w.manifest, w.paths, *record, health);
  CHECK(wizard.Page() == WizardPage::kResume);
  wizard.Resume();
  TickWhile(wizard, WizardPage::kChecking);
  TickWhile(wizard, WizardPage::kInstalling);
  CHECK(wizard.Page() == WizardPage::kDone);
  CHECK(wizard.Finish().empty());
  CHECK(HasInstallMarker(target));
}

TEST(wizard_cancel_then_start_over_deletes_only_its_files) {
  World w = MakeWorld("startover");
  w.files["Regions/big.rgn"] = test::Pattern(64 << 20, 5);
  w.manifest = test::ManifestFor(w.files);
  test::WriteBytes(w.image, test::BuildXiso(w.files, 0x20600));
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.PickSource(w.image);
  TickWhile(wizard, WizardPage::kChecking);
  const fs::path target = wizard.EffectiveTarget();
  test::PressInstall(wizard);
  test::WriteBytes(target / "keep.txt", test::Pattern(5, 1));
  while (wizard.Job()->BytesDone() == 0 && !wizard.Job()->Finished()) std::this_thread::yield();
  wizard.Cancel();
  TickWhile(wizard, WizardPage::kInstalling);
  if (wizard.Page() != WizardPage::kCancelled) {
    std::fprintf(stderr, "  (the copy finished before the cancel landed)\n");
    return;
  }
  wizard.RequestStartOver();
  wizard.StartOver();
  CHECK(wizard.Page() == WizardPage::kWelcome);
  CHECK(fs::exists(target / "keep.txt"));
  CHECK(!fs::exists(target / "default.xex"));
  CHECK(!fs::exists(target / "Regions"));
  CHECK(!fs::exists(w.paths.InstallRecord()));
}

TEST(wizard_shader_page_quit_is_a_button_not_the_footer_link) {
  CHECK(QuitPlacementFor(WizardPage::kPreparingShaders) == QuitPlacement::kPageButton);
  // The small link stays where it was, and nothing shows two Quits.
  CHECK(QuitPlacementFor(WizardPage::kWelcome) == QuitPlacement::kFooterLink);
  CHECK(QuitPlacementFor(WizardPage::kPreflight) == QuitPlacement::kFooterLink);
  for (WizardPage page : {WizardPage::kChecking, WizardPage::kOptions, WizardPage::kInstalling,
                          WizardPage::kProblems, WizardPage::kFailed, WizardPage::kCancelled,
                          WizardPage::kResume, WizardPage::kDone}) {
    CHECK(QuitPlacementFor(page) == QuitPlacement::kNone);
  }
}

TEST(wizard_explains_an_xbox_disc_in_the_pc_drive) {
  World w = MakeWorld("disc_in_drive");
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  OpticalVolume xbox;
  xbox.root = "E:\\";
  xbox.total_bytes = 390ull << 20;
  xbox.has_video_ts = true;
  std::vector<OpticalVolume> drives;  // What the drives hold now.
  std::atomic<int> scans{0};
  const auto scanner = [&drives, &scans] {
    ++scans;
    return drives;
  };
  const auto settle = [&wizard] {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (int i = 0; i < 20 && std::chrono::steady_clock::now() < deadline; ++i) {
      wizard.Tick();
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
  };
  // Opened with an empty drive: nothing to say.
  wizard.CheckDiscDrives(scanner);
  settle();
  CHECK(!wizard.UnreadableDisc().has_value());
  // The player puts the disc in: the media-arrival check finds it.
  drives = {xbox};
  wizard.CheckDiscDrives(scanner);
  settle();
  CHECK(wizard.UnreadableDisc().has_value());
  CHECK(wizard.UnreadableDisc() && wizard.UnreadableDisc()->root == fs::path("E:\\"));
  // And takes it out again.
  drives.clear();
  wizard.CheckDiscDrives(scanner);
  settle();
  CHECK(!wizard.UnreadableDisc().has_value());
  CHECK_EQ(scans.load(), 3);  // Once per call: no polling.
}

TEST(wizard_disc_check_during_a_check_runs_again_after) {
  World w = MakeWorld("disc_twice");
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  OpticalVolume xbox;
  xbox.root = "E:\\";
  xbox.total_bytes = 390ull << 20;
  xbox.has_video_ts = true;
  std::atomic<bool> release{false};
  std::atomic<int> scans{0};
  const auto scanner = [&] {
    // The first scan is slow and sees an empty drive; the disc arrives meanwhile.
    if (++scans == 1) {
      while (!release) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      return std::vector<OpticalVolume>{};
    }
    return std::vector<OpticalVolume>{xbox};
  };
  wizard.CheckDiscDrives(scanner);
  wizard.CheckDiscDrives(scanner);  // Media arrived while the first scan ran.
  release = true;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (!wizard.UnreadableDisc() && std::chrono::steady_clock::now() < deadline) {
    wizard.Tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  CHECK(wizard.UnreadableDisc().has_value());
  CHECK_EQ(scans.load(), 2);
}
