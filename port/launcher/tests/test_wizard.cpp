// eatlead launcher tests - the wizard flow, driven the way the dialog drives it

#include <atomic>
#include <mutex>
#include <vector>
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
  CHECK(!wizard.DiscToExplain().has_value());
  // The player puts the disc in: the media-arrival check finds it.
  drives = {xbox};
  wizard.CheckDiscDrives(scanner);
  settle();
  CHECK(wizard.DiscToExplain().has_value());
  CHECK(wizard.DiscToExplain() && wizard.DiscToExplain()->root == fs::path("E:\\"));
  // And takes it out again.
  drives.clear();
  wizard.CheckDiscDrives(scanner);
  settle();
  CHECK(!wizard.DiscToExplain().has_value());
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
  while (!wizard.DiscToExplain() && std::chrono::steady_clock::now() < deadline) {
    wizard.Tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  CHECK(wizard.DiscToExplain().has_value());
  CHECK_EQ(scans.load(), 2);
}

// Deleting the disc image after the install -----------------------------------------------------

namespace {

/** A pretend Recycle Bin and delete that only count and remember. */
struct FakeBin {
  RecycleOutcome outcome = RecycleOutcome::kRecycled;
  std::vector<fs::path> recycled;
  std::vector<fs::path> removed;
  std::mutex mutex;

  IsoRemover Remover() {
    IsoRemover remover;
    remover.recycle = [this](const fs::path& path) {
      std::lock_guard lock(mutex);
      recycled.push_back(path);
      if (outcome == RecycleOutcome::kRecycled) fs::remove(path);
      return RecycleResult{outcome, outcome == RecycleOutcome::kFailed ? "in use" : ""};
    };
    remover.remove = [this](const fs::path& path) {
      std::lock_guard lock(mutex);
      removed.push_back(path);
      fs::remove(path);
      return std::string();
    };
    return remover;
  }
};

/** A clean copy from the image, ending on Done. */
void CopyToDone(WizardModel& wizard, const fs::path& source) {
  wizard.PickSource(source);
  TickWhile(wizard, WizardPage::kChecking);
  test::PressInstall(wizard);
  TickWhile(wizard, WizardPage::kInstalling);
}

/** Ticks until the delete has an outcome (or the wizard finished). */
void TickDelete(WizardModel& wizard) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (!wizard.Finished() && wizard.IsoState() == WizardModel::IsoDeleteState::kWorking &&
         std::chrono::steady_clock::now() < deadline) {
    wizard.Tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

}  // namespace

TEST(iso_delete_offered_unticked_after_a_verified_copy) {
  World w = MakeWorld("iso_offer");
  FakeBin bin;  // Outlives the wizard, whose delete may still be running.
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.SetIsoRemover(bin.Remover());
  CopyToDone(wizard, w.image);
  CHECK(wizard.Page() == WizardPage::kDone);
  const auto offer = wizard.DeleteIsoOffer();
  CHECK(offer.has_value());
  CHECK(offer && offer->name == "Eat Lead.iso" && offer->size == fs::file_size(w.image));
  CHECK(!wizard.DeleteIso());  // Unticked.
  // Left unticked: Play finishes and the file is never touched.
  CHECK(wizard.Finish().empty());
  CHECK(wizard.Finished());
  CHECK(fs::exists(w.image));
  CHECK(bin.recycled.empty() && bin.removed.empty());
}

TEST(iso_delete_ticked_goes_to_the_recycle_bin) {
  World w = MakeWorld("iso_recycle");
  FakeBin bin;  // Outlives the wizard, whose delete may still be running.
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.SetIsoRemover(bin.Remover());
  CopyToDone(wizard, w.image);
  wizard.SetDeleteIso(true);
  CHECK(wizard.Finish().empty());
  CHECK(!wizard.Finished());  // Not until the file has gone.
  TickDelete(wizard);
  CHECK(wizard.Finished());
  CHECK_EQ(bin.recycled.size(), size_t(1));
  CHECK(bin.recycled.size() == 1 && bin.recycled[0] == fs::absolute(w.image));
  CHECK(bin.removed.empty());  // Never deleted for good without asking.
  CHECK(!fs::exists(w.image));
  // The install stands on its own.
  CHECK(CheckInstall(wizard.Record(), w.manifest).health == InstallHealth::kOk);
}

TEST(iso_delete_not_offered_for_a_folder_or_playing_from_the_image) {
  {
    World w = MakeWorld("iso_folder");
    WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
    wizard.PickSource(w.folder);
    TickWhile(wizard, WizardPage::kChecking);
    wizard.SetChoice(InstallChoice::kCopy);  // Even copied from an extracted folder.
    test::PressInstall(wizard);
    TickWhile(wizard, WizardPage::kInstalling);
    CHECK(wizard.Page() == WizardPage::kDone);
    CHECK(!wizard.DeleteIsoOffer().has_value());
    wizard.SetDeleteIso(true);  // Even if asked anyway.
    CHECK(wizard.Finish().empty());
    CHECK(wizard.Finished());
    CHECK(fs::exists(w.folder / "default.xex"));
  }
  {
    World w = MakeWorld("iso_play_image");
    FakeBin bin;  // Outlives the wizard, whose delete may still be running.
    WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
    wizard.SetIsoRemover(bin.Remover());
    wizard.PickSource(w.image);
    TickWhile(wizard, WizardPage::kChecking);
    wizard.SetChoice(InstallChoice::kUseImage);  // The game plays from it: never offered.
    test::PressInstall(wizard);
    TickWhile(wizard, WizardPage::kInstalling);
    CHECK(wizard.Page() == WizardPage::kDone);
    CHECK(!wizard.DeleteIsoOffer().has_value());
    wizard.SetDeleteIso(true);
    CHECK(wizard.Finish().empty());
    CHECK(wizard.Finished() && fs::exists(w.image) && bin.recycled.empty());
  }
}

TEST(iso_delete_not_offered_after_accepting_damaged_files) {
  World w = MakeWorld("iso_damaged");
  w.files["Maps/A.map"] = test::Pattern(10000, 99);  // Differs from the manifest.
  test::WriteBytes(w.image, test::BuildXiso(w.files, 0x20600));
  FakeBin bin;  // Outlives the wizard, whose delete may still be running.
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.SetIsoRemover(bin.Remover());
  CopyToDone(wizard, w.image);
  CHECK(wizard.Page() == WizardPage::kProblems);
  wizard.AcceptProblems();
  TickWhile(wizard, WizardPage::kPreparingShaders);
  CHECK(wizard.Page() == WizardPage::kDone);
  CHECK(!wizard.DeleteIsoOffer().has_value());
  wizard.SetDeleteIso(true);
  CHECK(wizard.Finish().empty());
  CHECK(wizard.Finished() && fs::exists(w.image) && bin.recycled.empty());
}

TEST(iso_delete_not_offered_after_a_resumed_copy) {
  World w = MakeWorld("iso_resumed");
  {
    WizardModel first(w.manifest, w.paths, std::nullopt, {});
    first.CancelAfterFilesForTesting(2);
    CopyToDone(first, w.image);
    CHECK(first.Page() == WizardPage::kCancelled);
  }
  FakeBin bin;  // Outlives the wizard, whose delete may still be running.
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.SetIsoRemover(bin.Remover());
  CopyToDone(wizard, w.image);  // Resumes from the journal: the first files aren't hashed again.
  CHECK(wizard.Page() == WizardPage::kDone);
  CHECK(wizard.Report().resumed);
  CHECK(!wizard.DeleteIsoOffer().has_value());
}

TEST(iso_delete_refuses_a_replaced_or_changed_file) {
  // Each way the file at that path can stop being the one installed from. The install is kept
  // and the file is left alone; nothing is recycled or deleted.
  enum class Change { kCopiedOver, kReplacedSameSize, kTouched, kResized, kTruncated, kGone };
  for (Change change : {Change::kCopiedOver, Change::kReplacedSameSize, Change::kTouched, Change::kResized,
                        Change::kTruncated, Change::kGone}) {
    World w = MakeWorld("iso_changed_" + std::to_string(static_cast<int>(change)));
    FakeBin bin;  // Outlives the wizard, whose delete may still be running.
    WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
    wizard.SetIsoRemover(bin.Remover());
    CopyToDone(wizard, w.image);
    CHECK(wizard.DeleteIsoOffer().has_value());
    const auto write_time = fs::last_write_time(w.image);
    switch (change) {
      case Change::kCopiedOver: {
        // Another disc image copied over it, as a player would.
        test::FileMap other = w.files;
        other["Maps/B.map"] = test::Pattern(1, 77);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        test::WriteBytes(w.image, test::BuildXiso(other, 0x20600));
        break;
      }
      case Change::kReplacedSameSize: {
        // Another image cut to exactly the same size, with the same last-write time put back.
        test::FileMap other = w.files;
        other["readme.txt"] = test::Pattern(10, 78);
        std::vector<uint8_t> bytes = test::BuildXiso(other, 0x20600);
        bytes.resize(fs::file_size(w.image));
        test::WriteBytes(w.image, bytes);
        fs::last_write_time(w.image, write_time);
        break;
      }
      case Change::kTouched:
        fs::last_write_time(w.image, write_time + std::chrono::seconds(5));
        break;
      case Change::kResized:
        fs::resize_file(w.image, fs::file_size(w.image) + 2048);
        fs::last_write_time(w.image, write_time);
        break;
      case Change::kTruncated:
        // Cut short (a copy that stopped), with the time put back: still opens, same root.
        fs::resize_file(w.image, fs::file_size(w.image) - 2048);
        fs::last_write_time(w.image, write_time);
        break;
      case Change::kGone: {
        // Windows refuses while the wizard still has the image open, as it would for the player.
        std::error_code ec;
        fs::rename(w.image, w.image.parent_path() / "moved.iso", ec);
        if (ec) continue;
        break;
      }
    }
    wizard.SetDeleteIso(true);
    CHECK(wizard.Finish().empty());
    TickDelete(wizard);
    CHECK(wizard.IsoState() == WizardModel::IsoDeleteState::kFailed);
    CHECK(wizard.IsoMessage().find("left alone") != std::string::npos);
    CHECK(bin.recycled.empty() && bin.removed.empty());
    CHECK(change == Change::kGone || fs::exists(w.image));
    // A failed delete never fails the install: the record is saved and Play finishes.
    CHECK(CheckInstall(wizard.Record(), w.manifest).health == InstallHealth::kOk);
    CHECK(wizard.Finish().empty());
    CHECK(wizard.Finished());
  }
}

TEST(iso_delete_asks_before_deleting_for_good) {
  for (bool answer : {false, true}) {
    World w = MakeWorld(answer ? "iso_nuke_yes" : "iso_nuke_no");
    FakeBin bin;  // Outlives the wizard, whose delete may still be running.
    WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
    bin.outcome = RecycleOutcome::kNotRecyclable;  // Too big for the bin, or a USB drive.
    wizard.SetIsoRemover(bin.Remover());
    CopyToDone(wizard, w.image);
    wizard.SetDeleteIso(true);
    CHECK(wizard.Finish().empty());
    TickDelete(wizard);
    CHECK(wizard.IsoState() == WizardModel::IsoDeleteState::kAskPermanent);
    CHECK(!wizard.Finished());
    CHECK(fs::exists(w.image) && bin.removed.empty());
    CHECK(wizard.Finish().empty());  // Play alone doesn't answer the question.
    CHECK(!wizard.Finished() && fs::exists(w.image));
    wizard.AnswerPermanentDelete(answer);
    CHECK(wizard.Finished());
    CHECK_EQ(fs::exists(w.image), !answer);
    CHECK_EQ(bin.removed.size(), size_t(answer ? 1 : 0));
  }
}

TEST(iso_delete_checks_again_before_deleting_for_good) {
  World w = MakeWorld("iso_nuke_changed");
  FakeBin bin;  // Outlives the wizard, whose delete may still be running.
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  bin.outcome = RecycleOutcome::kNotRecyclable;
  wizard.SetIsoRemover(bin.Remover());
  CopyToDone(wizard, w.image);
  wizard.SetDeleteIso(true);
  CHECK(wizard.Finish().empty());
  TickDelete(wizard);
  CHECK(wizard.IsoState() == WizardModel::IsoDeleteState::kAskPermanent);
  // While the question is up, a different file takes its place.
  fs::last_write_time(w.image, fs::last_write_time(w.image) + std::chrono::seconds(5));
  wizard.AnswerPermanentDelete(true);
  CHECK(wizard.IsoState() == WizardModel::IsoDeleteState::kFailed);
  CHECK(fs::exists(w.image) && bin.removed.empty());
  CHECK(wizard.Finish().empty() && wizard.Finished());
}

TEST(iso_delete_for_good_only_answers_its_own_question) {
  // AnswerPermanentDelete(true) is the one call that deletes for good. Anywhere but on its own
  // question it does nothing: before Play, after the file went to the bin, after a failure.
  World w = MakeWorld("iso_nuke_stray");
  FakeBin bin;  // Outlives the wizard, whose delete may still be running.
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  IsoRemover remover = bin.Remover();
  remover.recycle = [&bin](const fs::path& path) {
    std::lock_guard lock(bin.mutex);
    bin.recycled.push_back(path);  // "Recycled", but left in place so a stray delete would show.
    return RecycleResult{bin.outcome, bin.outcome == RecycleOutcome::kFailed ? "in use" : ""};
  };
  wizard.SetIsoRemover(remover);
  CopyToDone(wizard, w.image);
  CHECK(wizard.IsoState() == WizardModel::IsoDeleteState::kNone);
  wizard.SetDeleteIso(true);
  wizard.AnswerPermanentDelete(true);  // Ticked, but Play not pressed.
  CHECK(fs::exists(w.image) && bin.removed.empty() && !wizard.Finished());
  CHECK(wizard.Finish().empty());
  TickDelete(wizard);
  CHECK(wizard.Finished() && bin.recycled.size() == 1);
  wizard.AnswerPermanentDelete(true);  // After the bin took it.
  CHECK(fs::exists(w.image) && bin.removed.empty());

  World w2 = MakeWorld("iso_nuke_stray_failed");
  FakeBin bin2;
  WizardModel failed(w2.manifest, w2.paths, std::nullopt, {});
  bin2.outcome = RecycleOutcome::kFailed;
  failed.SetIsoRemover(bin2.Remover());
  CopyToDone(failed, w2.image);
  failed.SetDeleteIso(true);
  CHECK(failed.Finish().empty());
  TickDelete(failed);
  CHECK(failed.IsoState() == WizardModel::IsoDeleteState::kFailed);
  failed.AnswerPermanentDelete(true);  // After a failure.
  CHECK(fs::exists(w2.image) && bin2.removed.empty());
  CHECK(failed.IsoState() == WizardModel::IsoDeleteState::kFailed);
}

TEST(iso_identity_with_nothing_recorded_is_refused) {
  World w = MakeWorld("iso_identity_empty");
  CHECK(!WhyNotSameIso(IsoIdentity{}).empty());
  const std::optional<IsoIdentity> real = IdentifyIso(w.image);
  CHECK(real.has_value());
  if (!real) return;
  CHECK(WhyNotSameIso(*real).empty());
  // The right file, but nothing known about its contents: not enough to delete it.
  IsoIdentity no_stamp = *real;
  no_stamp.root_stamp.clear();
  CHECK(!WhyNotSameIso(no_stamp).empty());
  IsoIdentity no_path = *real;
  no_path.path.clear();
  CHECK(!WhyNotSameIso(no_path).empty());
}

TEST(iso_delete_failure_never_fails_the_install) {
  World w = MakeWorld("iso_in_use");
  FakeBin bin;  // Outlives the wizard, whose delete may still be running.
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  bin.outcome = RecycleOutcome::kFailed;
  wizard.SetIsoRemover(bin.Remover());
  CopyToDone(wizard, w.image);
  wizard.SetDeleteIso(true);
  CHECK(wizard.Finish().empty());
  TickDelete(wizard);
  CHECK(wizard.IsoState() == WizardModel::IsoDeleteState::kFailed);
  CHECK(wizard.IsoMessage().find("in use") != std::string::npos);
  CHECK(fs::exists(w.image));
  CHECK(CheckInstall(wizard.Record(), w.manifest).health == InstallHealth::kOk);
  CHECK(wizard.Finish().empty() && wizard.Finished());
}

TEST(iso_recycle_only_when_the_bin_takes_it) {
  // Told to recycle a file bigger than the bin allows, Windows deletes it for good without a word,
  // so this decides first. Unknown settings never count as room.
  const uint64_t iso = 7'651'848ull << 10;  // 7.6 GB.
  CHECK(FitsRecycleBin(iso, RecycleBinLimits{49'741ull << 20, false}));
  CHECK(FitsRecycleBin(iso, RecycleBinLimits{iso, false}));
  CHECK(!FitsRecycleBin(iso, RecycleBinLimits{iso - 1, false}));
  CHECK(!FitsRecycleBin(iso, RecycleBinLimits{2'998ull << 20, false}));
  CHECK(!FitsRecycleBin(4ull << 40, RecycleBinLimits{49'741ull << 20, false}));
  CHECK(!FitsRecycleBin(iso, RecycleBinLimits{49'741ull << 20, true}));  // Bin turned off.
  CHECK(!FitsRecycleBin(iso, std::nullopt));
}

TEST(iso_delete_waits_for_the_installed_game_to_be_on_disk) {
  World w = MakeWorld("iso_flush");
  FakeBin bin;
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.SetIsoRemover(bin.Remover());
  CopyToDone(wizard, w.image);
  const fs::path target = wizard.EffectiveTarget();
  CHECK(FlushInstalledFiles(target, w.manifest).empty());
  // A game file that can't be flushed (gone, here) keeps the image: the only other copy.
  fs::rename(target / "Maps" / "A.map", target / "Maps" / "A.map.away");
  CHECK(!FlushInstalledFiles(target, w.manifest).empty());
  wizard.SetDeleteIso(true);
  CHECK(wizard.Finish().empty());
  TickDelete(wizard);
  CHECK(wizard.IsoState() == WizardModel::IsoDeleteState::kFailed);
  CHECK(wizard.IsoMessage().find("was kept") != std::string::npos);
  CHECK(wizard.IsoMessage().find("repair") != std::string::npos);
  CHECK(fs::exists(w.image) && bin.recycled.empty());
}

TEST(iso_delete_says_so_when_the_file_went_anyway) {
  World w = MakeWorld("iso_went");
  FakeBin bin;
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  IsoRemover remover = bin.Remover();
  remover.recycle = [](const fs::path& path) {
    fs::remove(path);  // Gone, but reported as not done properly.
    return RecycleResult{RecycleOutcome::kFailed, "removed outright"};
  };
  wizard.SetIsoRemover(remover);
  CopyToDone(wizard, w.image);
  wizard.SetDeleteIso(true);
  CHECK(wizard.Finish().empty());
  TickDelete(wizard);
  CHECK(wizard.IsoState() == WizardModel::IsoDeleteState::kFailed);
  CHECK(wizard.IsoMessage().find("still there") == std::string::npos);
  CHECK(wizard.IsoMessage().find("is gone") != std::string::npos);
}
