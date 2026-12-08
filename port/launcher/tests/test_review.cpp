// eatlead launcher tests - the fixes for the milestone 1 review (notes/review-skips-installer.md §2).
// Each test fails without its fix.

#include <atomic>
#include <chrono>
#include <set>
#include <thread>

#include "core/install_job.h"
#include "core/install_state.h"
#include "core/pick_wait.h"
#include "core/safe_path.h"
#include "core/wizard_model.h"
#include "fixtures.h"
#include "wizard_util.h"

using namespace eatlead::launcher;

namespace {

InstallReport RunToEnd(InstallJob& job) {
  job.Start();
  while (!job.Finished() && job.State() != JobState::kNeedsDecision) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return job.Report();
}

void TickWhile(WizardModel& wizard, WizardPage from) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (wizard.Page() == from && std::chrono::steady_clock::now() < deadline) {
    wizard.Tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

struct Disc {
  test::FileMap files = test::FakeGame();
  DiscManifest manifest = test::ManifestFor(files);
  fs::path image;
  std::unique_ptr<DiscImageSource> source;
};

Disc MakeDisc(const std::string& name, const test::FileMap& extra = {}) {
  Disc disc;
  test::FileMap on_disc = disc.files;
  for (const auto& [path, data] : extra) on_disc[path] = data;
  disc.image = test::TempDir(name + "_src") / "game.iso";
  test::WriteBytes(disc.image, test::BuildXiso(on_disc));
  if (auto opened = DiscImageSource::Open(disc.image)) disc.source = std::move(*opened);
  return disc;
}

InstallPlan Plan(Disc& disc, const fs::path& target) {
  InstallPlan plan{disc.source.get(), &disc.manifest, target, InstallMode::kCopy, "stamp"};
  plan.headroom = 0;
  return plan;
}

}  // namespace

// I1 -----------------------------------------------------------------------------------------------

TEST(review_i1_unreadable_names_in_an_image_are_refused) {
  for (const char* name : {"..", "a\x01b"}) {
    const fs::path image = test::TempDir("i1_names") / "bad.iso";
    test::WriteBytes(image, test::BuildXiso({{"default.xex", test::FakeXex(test::kTitle, 4096)},
                                              {name, test::Pattern(64, 1)}}));
    CHECK(!DiscImageSource::Open(image).has_value());
  }
}

TEST(review_i1_paths_stay_inside_the_target) {
  const fs::path root = test::TempDir("i1_contained");
  CHECK(ContainedPath(root, "Maps/A.map").has_value());
  for (const char* bad : {"C:version.dll", "/etc/passwd", "a/../../x", "..", "Maps/../../x", "nul",
                          "Maps/con.txt", "x.", "a//b", "a/", "a\\b", ""}) {
    CHECK(!ContainedPath(root, bad).has_value());
  }
  // The manifest refuses them too.
  const std::string head = "manifest 1\nid x\ntitle 445007EB\nentry default.xex\n"
                           "file 1 99aa06d3014798d86001c324468d497f default.xex\n";
  CHECK(!DiscManifest::Parse(head + "file 1 99aa06d3014798d86001c324468d497f C:version.dll\n"));
  CHECK(!DiscManifest::Parse(head + "file 1 99aa06d3014798d86001c324468d497f Maps/nul\n"));
}

TEST(review_i1_files_outside_the_manifest_are_never_copied) {
  Disc disc = MakeDisc("i1_extra", {{"extra.dll", test::Pattern(100, 9)}, {"Maps/planted.exe", test::Pattern(50, 8)}});
  const fs::path target = test::TempDir("i1_extra_target");
  InstallJob job(Plan(disc, target));
  const InstallReport report = RunToEnd(job);
  CHECK(report.state == JobState::kDone);
  CHECK_EQ(report.extra_files, uint64_t(2));
  CHECK(!fs::exists(target / "extra.dll"));
  CHECK(!fs::exists(target / "Maps" / "planted.exe"));
  CHECK(fs::exists(target / "Maps" / "A.map"));
}

TEST(review_i1_start_over_never_deletes_outside_the_target) {
  Disc disc = MakeDisc("i1_delete");
  const fs::path root = test::TempDir("i1_delete_target");
  const fs::path target = root / "game";
  const fs::path outside = root / "outside.txt";
  test::WriteBytes(outside, test::Pattern(10, 1));
  {
    InstallJob job(Plan(disc, target));
    CHECK(RunToEnd(job).state == JobState::kDone);
  }
  // A journal naming files outside the target (an absolute path, and a climb out).
  const std::string journal = "eatlead-install 1 test-r1 stamp\nD " + PathToUtf8(outside) +
                              "\nM ../outside.txt\nD C:outside.txt\n";
  test::WriteBytes(target / kJournalName, {journal.begin(), journal.end()});
  DeletePartialInstall(target, disc.manifest);
  CHECK(fs::exists(outside));
  CHECK(!fs::exists(target / "Maps" / "A.map"));
}

// I2 -----------------------------------------------------------------------------------------------

TEST(review_i2_a_repair_only_needs_the_missing_files) {
  Disc disc = MakeDisc("i2_repair");
  const fs::path target = test::TempDir("i2_repair_target");
  {
    InstallJob job(Plan(disc, target));
    CHECK(RunToEnd(job).state == JobState::kDone);
  }
  // Damage the executable, as the startup check would find it.
  test::WriteBytes(target / "default.xex", test::Pattern(100, 3));
  InstallPlan plan = Plan(disc, target);
  const uint64_t largest = disc.files["Regions/big.rgn"].size();
  const uint64_t xex = disc.files["default.xex"].size();
  CHECK_EQ(BytesStillNeeded(plan), xex + largest);
  CHECK(BytesStillNeeded(plan) < disc.manifest.TotalBytes());
  // With much less free space than a full copy, the repair still runs.
  plan.free_space = [&](const fs::path&) { return std::optional<uint64_t>(xex + largest + 1); };
  InstallJob job(plan);
  CHECK(RunToEnd(job).state == JobState::kDone);
  CHECK(test::ReadBytes(target / "default.xex") == disc.files["default.xex"]);
}

TEST(review_i2_wizard_repairs_in_place_by_default) {
  const fs::path root = test::TempDir("i2_wizard");
  Disc disc = MakeDisc("i2_wizard_disc");
  LauncherPaths paths;
  paths.exe_dir = root / "program";
  paths.config_root = root / "config";
  paths.local_root = root / "local";
  fs::create_directories(paths.exe_dir);
  const fs::path custom = root / "D-drive" / "My Games" / "Eat Lead";
  {
    InstallJob job(Plan(disc, custom));
    CHECK(RunToEnd(job).state == JobState::kDone);
  }
  InstallRecord record;
  record.kind = InstallKind::kCopy;
  record.game_path = custom;
  test::WriteBytes(custom / "default.xex", test::Pattern(100, 3));
  const HealthReport health = CheckInstall(record, disc.manifest);
  CHECK(health.health == InstallHealth::kChanged);
  WizardModel wizard(disc.manifest, paths, record, health);
  wizard.SetFreeSpaceProvider([](const fs::path&) { return std::optional<uint64_t>(4u << 20); }, 0);
  wizard.PickSource(disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.EffectiveTarget() == custom);  // Not a second copy next to the program.
  CHECK(wizard.Space().enough);
  CHECK(wizard.CanStart());
}

// I3 -----------------------------------------------------------------------------------------------

TEST(review_i3_the_job_refuses_when_space_is_short) {
  Disc disc = MakeDisc("i3_job");
  const fs::path target = test::TempDir("i3_job_target");
  InstallPlan plan = Plan(disc, target);
  plan.free_space = [](const fs::path&) { return std::optional<uint64_t>(1000); };
  InstallJob job(plan);
  const InstallReport report = RunToEnd(job);
  CHECK(report.state == JobState::kFailed);
  CHECK(report.error.find("free space") != std::string::npos);
  CHECK(!fs::exists(target / "Maps" / "A.map"));
}

TEST(review_i3_a_refused_repair_leaves_the_install_alone) {
  Disc disc = MakeDisc("i3_keep");
  const fs::path target = test::TempDir("i3_keep_target");
  {
    InstallJob job(Plan(disc, target));
    CHECK(RunToEnd(job).state == JobState::kDone);
  }
  fs::remove(target / "Maps" / "B.map");
  InstallPlan plan = Plan(disc, target);
  plan.free_space = [](const fs::path&) { return std::optional<uint64_t>(0); };
  InstallJob job(plan);
  CHECK(RunToEnd(job).state == JobState::kFailed);
  CHECK(HasInstallMarker(target));  // The precheck didn't un-install the game.
}

TEST(review_i3_wizard_cannot_start_without_space) {
  const fs::path root = test::TempDir("i3_wizard");
  Disc disc = MakeDisc("i3_wizard_disc");
  LauncherPaths paths;
  paths.exe_dir = root / "program";
  paths.config_root = root / "config";
  paths.local_root = root / "local";
  fs::create_directories(paths.exe_dir);
  WizardModel wizard(disc.manifest, paths, std::nullopt, {});
  wizard.SetFreeSpaceProvider([](const fs::path&) { return std::optional<uint64_t>(1000); }, 0);
  wizard.PickSource(disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Space().known && !wizard.Space().enough);
  CHECK(!wizard.CanStart());
  test::PressInstall(wizard);
  CHECK(wizard.Page() == WizardPage::kOptions);
}

TEST(review_i3_a_copy_in_progress_is_not_installed) {
  Disc disc = MakeDisc("i3_marker");
  const fs::path target = test::TempDir("i3_marker_target");
  {
    InstallJob job(Plan(disc, target));
    CHECK(RunToEnd(job).state == JobState::kDone);
  }
  InstallRecord record;
  record.kind = InstallKind::kCopy;
  record.game_path = target;
  CHECK(CheckInstall(record, disc.manifest).health == InstallHealth::kOk);
  // A second copy over it, stopped after its first file (deterministically, from the worker).
  InstallPlan plan = Plan(disc, target);
  InstallJob* running = nullptr;
  plan.after_file = [&] { running->Cancel(); };
  InstallJob job(plan);
  running = &job;
  CHECK(RunToEnd(job).state == JobState::kCancelled);
  CHECK(CheckInstall(record, disc.manifest).health != InstallHealth::kOk);
}

// I5, I6, I7 ---------------------------------------------------------------------------------------

namespace {

struct WizardWorld {
  Disc disc;
  LauncherPaths paths;
};

WizardWorld MakeWizardWorld(const std::string& name) {
  WizardWorld w{MakeDisc(name + "_disc"), {}};
  const fs::path root = test::TempDir(name);
  w.paths.exe_dir = root / "program";
  w.paths.config_root = root / "config";
  w.paths.local_root = root / "local";
  fs::create_directories(w.paths.exe_dir);
  return w;
}

}  // namespace

TEST(review_i5_start_over_needs_confirming) {
  WizardWorld w = MakeWizardWorld("i5");
  WizardModel wizard(w.disc.manifest, w.paths, std::nullopt, {});
  wizard.SetFreeSpaceProvider({}, 0);
  wizard.PickSource(w.disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  const fs::path target = wizard.EffectiveTarget();
  wizard.CancelAfterFilesForTesting(2);
  test::PressInstall(wizard);
  TickWhile(wizard, WizardPage::kInstalling);
  CHECK(wizard.Page() == WizardPage::kCancelled);
  CHECK(fs::exists(target / kJournalName));
  wizard.StartOver();  // One stray click: nothing happens.
  CHECK(wizard.Page() == WizardPage::kCancelled);
  CHECK(fs::exists(target / kJournalName));
  wizard.RequestStartOver();
  wizard.CancelStartOver();
  wizard.StartOver();
  CHECK(fs::exists(target / kJournalName));
  wizard.RequestStartOver();
  wizard.StartOver();
  CHECK(wizard.Page() == WizardPage::kWelcome);
  CHECK(!fs::exists(target / kJournalName));
}

TEST(review_i6_a_cancelled_verify_keeps_the_install) {
  WizardWorld w = MakeWizardWorld("i6");
  const fs::path target = w.paths.exe_dir / "game";
  {
    InstallPlan plan{w.disc.source.get(), &w.disc.manifest, target, InstallMode::kCopy, "s"};
    plan.headroom = 0;
    InstallJob job(plan);
    CHECK(RunToEnd(job).state == JobState::kDone);
  }
  InstallRecord record;
  record.kind = InstallKind::kCopy;
  record.game_path = target;
  CHECK(record.Save(w.paths.InstallRecord()).has_value());
  WizardModel wizard(w.disc.manifest, w.paths, record, CheckInstall(record, w.disc.manifest));
  wizard.CancelAfterFilesForTesting(1);
  wizard.BeginVerify(record);
  TickWhile(wizard, WizardPage::kChecking);
  TickWhile(wizard, WizardPage::kInstalling);
  CHECK(wizard.Page() == WizardPage::kCancelled);
  // Whatever the player presses on the paused page, the install stays.
  wizard.RequestStartOver();
  wizard.StartOver();
  CHECK(fs::exists(w.paths.InstallRecord()));
  CHECK(HasInstallMarker(target));
  CHECK(wizard.Finished());
  CHECK(wizard.Record() && wizard.Record()->game_path == target);
}

TEST(review_i7_long_install_paths_are_refused_up_front) {
  WizardWorld w = MakeWizardWorld("i7");
  WizardModel wizard(w.disc.manifest, w.paths, std::nullopt, {});
  wizard.SetFreeSpaceProvider({}, 0);
  wizard.PickSource(w.disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  fs::path deep = w.paths.exe_dir;
  while (PathToUtf8(deep).size() <= kMaxTargetLength) deep /= "a-rather-long-folder-name";
  wizard.SetTargetChoice(deep);
  CHECK(wizard.TargetProblem().find("too long") != std::string::npos);
  CHECK(!wizard.CanStart());
}

// Re-review R1-R4 ------------------------------------------------------------------------------------

TEST(review_r2_odd_extra_names_dont_reject_a_good_image) {
  // Names that are unsafe on Windows but not in the manifest: the image opens, the game installs,
  // and none of them is written.
  Disc disc = MakeDisc("r2", {{"aux.dat", test::Pattern(10, 1)},
                              {"C:version.dll", test::Pattern(10, 2)},
                              {"Maps/nul", test::Pattern(10, 3)}});
  CHECK(disc.source != nullptr);
  if (!disc.source) return;
  const fs::path target = test::TempDir("r2_target");
  // Listed rather than asked for by name: on Windows "nul" names the null device, so a lookup
  // can't tell whether a file of that name was written.
  const auto names = [](const fs::path& dir) {
    std::set<std::string> found;
    for (const auto& entry : fs::directory_iterator(dir)) found.insert(entry.path().filename().string());
    return found;
  };
  // On Windows "C:version.dll" under the target is drive-relative: a stray write would land in the
  // current folder (as "version.dll"), or make a stream on a file named "C". Watch both places.
  const std::set<std::string> cwd_before = names(fs::current_path());
  InstallJob job(Plan(disc, target));
  const InstallReport report = RunToEnd(job);
  CHECK(report.state == JobState::kDone);
  CHECK_EQ(report.extra_files, uint64_t(3));
  CHECK(!names(target).contains("aux.dat"));
  CHECK(!names(target).contains("C:version.dll"));
  CHECK(!names(target).contains("C"));
  CHECK(names(fs::current_path()) == cwd_before);
  CHECK(!names(target / "Maps").contains("nul"));
  CHECK(names(target / "Maps").contains("A.map"));
}

TEST(review_r1_install_never_waits_for_the_space_check_on_the_ui_thread) {
  // Pressing Install takes fresh numbers: the target check (about 11,000 file sizes on a repair)
  // must run on the background thread, never inside the press.
  WizardWorld w = MakeWizardWorld("r1_install");
  std::atomic<bool> on_caller_thread{false};
  const auto caller = std::this_thread::get_id();
  WizardModel wizard(w.disc.manifest, w.paths, std::nullopt, {});
  wizard.SetFreeSpaceProvider([&](const fs::path&) {
    if (std::this_thread::get_id() == caller) on_caller_thread = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));  // A slow disk.
    return std::optional<uint64_t>(1ull << 40);
  }, 0);
  wizard.PickSource(w.disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Page() == WizardPage::kOptions);
  const auto pressed = std::chrono::steady_clock::now();
  wizard.StartInstall();
  CHECK(std::chrono::steady_clock::now() - pressed < std::chrono::milliseconds(150));
  CHECK(wizard.InstallRequested() && wizard.Page() == WizardPage::kOptions);
  // The frames that follow start it once the numbers are in.
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (wizard.InstallRequested() && std::chrono::steady_clock::now() < deadline) {
    const auto frame = std::chrono::steady_clock::now();
    wizard.Tick();
    CHECK(std::chrono::steady_clock::now() - frame < std::chrono::milliseconds(150));
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  CHECK(wizard.Page() == WizardPage::kInstalling);
  CHECK(!on_caller_thread);
  wizard.Cancel();
  TickWhile(wizard, WizardPage::kInstalling);
}

TEST(review_r1_a_pending_install_is_dropped_when_the_target_changes) {
  // Install was pressed for one folder; the player changed it before the numbers were in. The
  // copy must not start into the new folder without a fresh press.
  WizardWorld w = MakeWizardWorld("r1_pending");
  WizardModel wizard(w.disc.manifest, w.paths, std::nullopt, {});
  wizard.SetFreeSpaceProvider([](const fs::path&) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    return std::optional<uint64_t>(1ull << 40);
  }, 0);
  wizard.PickSource(w.disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  wizard.StartInstall();
  CHECK(wizard.InstallRequested());
  CHECK(wizard.SetTargetChoice(w.paths.exe_dir / "elsewhere"));
  CHECK(!wizard.InstallRequested());
  for (int i = 0; i < 100; ++i) {
    wizard.Tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  CHECK(wizard.Page() == WizardPage::kOptions);
  // The same for the install choice.
  wizard.StartInstall();
  wizard.SetChoice(InstallChoice::kUseImage);
  CHECK(!wizard.InstallRequested());
  for (int i = 0; i < 100; ++i) {
    wizard.Tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  CHECK(wizard.Page() == WizardPage::kOptions);
}

TEST(review_r1_target_check_runs_off_the_ui_thread_and_only_on_change) {
  WizardWorld w = MakeWizardWorld("r1");
  // Declared before the wizard: its background check may still be using them when it is destroyed.
  std::atomic<int> calls{0};
  std::atomic<bool> on_caller_thread{false};
  const auto caller = std::this_thread::get_id();
  WizardModel wizard(w.disc.manifest, w.paths, std::nullopt, {});
  wizard.SetFreeSpaceProvider([&](const fs::path&) {
    ++calls;
    if (std::this_thread::get_id() == caller) on_caller_thread = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));  // A slow disk.
    return std::optional<uint64_t>(1ull << 40);
  }, 0);
  wizard.PickSource(w.disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  // The first look doesn't wait for the disk.
  CHECK(wizard.PeekTargetStatus() == nullptr);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (!wizard.PeekTargetStatus() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  CHECK(wizard.PeekTargetStatus() != nullptr);
  CHECK(!on_caller_thread);
  CHECK_EQ(calls.load(), 1);
  // No timer: asking again later doesn't touch the disk again...
  std::this_thread::sleep_for(std::chrono::milliseconds(2200));
  for (int i = 0; i < 100; ++i) (void)wizard.PeekTargetStatus();
  CHECK_EQ(calls.load(), 1);
  // ...until something changes.
  wizard.RecheckTarget();
  CHECK(wizard.PeekTargetStatus() == nullptr);
}

TEST(review_r3_missed_clicks) {
  // Ordinary buttons: a quick move-and-click (not hovered the frame before) still counts.
  CHECK(AcceptMissedClick(true, false, false));
  CHECK(AcceptMissedClick(true, true, false));
  CHECK(!AcceptMissedClick(false, true, false));
  // Destructive buttons: only after the pointer rested on them.
  CHECK(!AcceptMissedClick(true, false, true));
  CHECK(AcceptMissedClick(true, true, true));
  CHECK(!AcceptMissedClick(false, true, true));
}

TEST(review_r4_start_over_during_a_repair_keeps_the_game) {
  WizardWorld w = MakeWizardWorld("r4");
  const fs::path target = w.paths.exe_dir / "game";
  {
    InstallPlan plan{w.disc.source.get(), &w.disc.manifest, target, InstallMode::kCopy, "s"};
    plan.headroom = 0;
    InstallJob job(plan);
    CHECK(RunToEnd(job).state == JobState::kDone);
  }
  InstallRecord record;
  record.kind = InstallKind::kCopy;
  record.game_path = target;
  record.files = w.disc.manifest.Files().size();
  CHECK(record.Save(w.paths.InstallRecord()).has_value());
  test::WriteBytes(target / "default.xex", test::Pattern(100, 3));  // Broken: a repair is offered.
  WizardModel wizard(w.disc.manifest, w.paths, record, CheckInstall(record, w.disc.manifest));
  wizard.SetFreeSpaceProvider({}, 0);
  wizard.PickSource(w.disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  wizard.CancelAfterFilesForTesting(2);
  test::PressInstall(wizard);
  TickWhile(wizard, WizardPage::kInstalling);
  CHECK(wizard.Page() == WizardPage::kCancelled);
  CHECK(wizard.RepairingExisting());
  wizard.RequestStartOver();
  wizard.StartOver();
  CHECK(wizard.Page() == WizardPage::kWelcome);
  CHECK(fs::exists(target / "Maps" / "A.map"));  // The installed game is still there.
  CHECK(fs::exists(target / "Regions" / "big.rgn"));
  CHECK(!fs::exists(target / kJournalName));
  CHECK(fs::exists(w.paths.InstallRecord()));
  // After a crash mid-repair, the next start still knows it's a repair.
  auto pending = InstallRecord::Load(w.paths.InstallRecord());
  CHECK(pending && pending->files > 0);
}

// Re-review 3: Q8 ------------------------------------------------------------------------------------

TEST(review_q8_a_late_target_pick_cant_move_an_install) {
  WizardWorld w = MakeWizardWorld("q8_target");
  WizardModel wizard(w.disc.manifest, w.paths, std::nullopt, {});
  wizard.SetFreeSpaceProvider({}, 0);
  wizard.PickSource(w.disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Page() == WizardPage::kOptions);
  const fs::path target = wizard.EffectiveTarget();
  const fs::path elsewhere = w.paths.exe_dir / "elsewhere";
  // "Change where it goes..." opens a picker; the player clicks Install while it is still open.
  const WizardModel::PickToken pick = wizard.BeginPick();
  wizard.CancelAfterFilesForTesting(2);
  test::PressInstall(wizard);
  TickWhile(wizard, WizardPage::kInstalling);
  CHECK(wizard.Page() == WizardPage::kCancelled);
  // Then they choose a folder: dropped, and so is a direct change off the Options page.
  CHECK(!wizard.ApplyPickedTarget(pick, elsewhere));
  CHECK(!wizard.SetTargetChoice(elsewhere));
  CHECK(wizard.EffectiveTarget() == target);
  // Start over still cleans up the copy that was made, where it was made.
  CHECK(fs::exists(target / kJournalName));
  wizard.RequestStartOver();
  wizard.StartOver();
  CHECK(!fs::exists(target / kJournalName));
  CHECK(!fs::exists(elsewhere));
}

TEST(review_q8_picks_apply_only_where_they_were_opened) {
  WizardWorld w = MakeWizardWorld("q8_source");
  WizardModel wizard(w.disc.manifest, w.paths, std::nullopt, {});
  wizard.SetFreeSpaceProvider({}, 0);
  // A picker opened on Welcome; meanwhile the player typed a path, went on, and came back.
  const WizardModel::PickToken stale = wizard.BeginPick();
  wizard.PickSource(w.disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  wizard.Back();
  CHECK(wizard.Page() == WizardPage::kWelcome);
  CHECK(!wizard.ApplyPickedSource(stale, w.disc.image));
  CHECK(wizard.Page() == WizardPage::kWelcome);
  // A picker opened here and now still works, for the source and then the target.
  CHECK(wizard.ApplyPickedSource(wizard.BeginPick(), w.disc.image));
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Page() == WizardPage::kOptions);
  const fs::path chosen = w.paths.exe_dir / "chosen";
  CHECK(wizard.ApplyPickedTarget(wizard.BeginPick(), chosen));
  CHECK(wizard.TargetChoice() == chosen);
  // A target picker opened on Options, then Back and through Checking to Options again: the old
  // picker's folder is dropped even though the page is the same.
  const WizardModel::PickToken earlier = wizard.BeginPick();
  wizard.Back();
  wizard.PickSource(w.disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Page() == WizardPage::kOptions);
  CHECK(!wizard.ApplyPickedTarget(earlier, w.paths.exe_dir / "late"));
  CHECK(wizard.TargetChoice() == chosen);
}

// Re-review 3: Q12 -----------------------------------------------------------------------------------

namespace {

/** A picker that never creates a window: every frame reports none, as the original bug did. */
void FramesWithoutWindow(PickWait& wait, PickWait::Clock::time_point from, std::chrono::milliseconds until) {
  for (auto t = std::chrono::milliseconds(0); t <= until; t += std::chrono::milliseconds(100)) {
    wait.Observe(false, from + t);
  }
}

}  // namespace

TEST(review_q12_a_picker_without_a_window_never_traps_the_player) {
  WizardWorld w = MakeWizardWorld("q12");
  WizardModel wizard(w.disc.manifest, w.paths, std::nullopt, {});
  wizard.SetFreeSpaceProvider({}, 0);
  const auto t0 = PickWait::Clock::now();

  // Quit works from the first frame of the wait, window or not.
  PickWait wait;
  wait.Begin(PickRequest::kImage, wizard.BeginPick(), t0);
  FramesWithoutWindow(wait, t0, std::chrono::milliseconds(1000));
  CHECK(wait.Active());
  CHECK(wait.QuitEnabled());
  CHECK(!wait.ShowNoWindowHelp());
  CHECK(!wait.PathEntryEnabled());

  // "Close it" with no window to close still ends the wait, and the late result is dropped.
  CHECK(!wait.Close(false));
  CHECK(!wait.Active());
  CHECK(!wait.Finish(PickRequest::kImage).has_value());
  CHECK(wizard.Page() == WizardPage::kWelcome);

  // After a few seconds without a window, the path box comes back; a typed path ends the wait and
  // goes through, and the picker's eventual answer is dropped.
  wait.Begin(PickRequest::kImage, wizard.BeginPick(), t0);
  FramesWithoutWindow(wait, t0, PickWait::kNoWindowGrace);
  CHECK(wait.ShowNoWindowHelp());
  CHECK(wait.PathEntryEnabled());
  wait.Abandon();
  wizard.PickSource(w.disc.image);
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Page() == WizardPage::kOptions);
  CHECK(!wait.Finish(PickRequest::kImage).has_value());

  // A picker that does show its window: no help text, its result applies, and "Close it" asks for
  // the window to be closed.
  wait.Begin(PickRequest::kTarget, wizard.BeginPick(), t0);
  wait.Observe(true, t0 + std::chrono::seconds(30));
  CHECK(!wait.ShowNoWindowHelp());
  const std::optional<WizardModel::PickToken> token = wait.Finish(PickRequest::kTarget);
  CHECK(token.has_value());
  CHECK(token && wizard.ApplyPickedTarget(*token, w.paths.exe_dir / "chosen"));
  wait.Begin(PickRequest::kTarget, wizard.BeginPick(), t0);
  CHECK(wait.Close(true));
  CHECK(!wait.Active());
}
