// eatlead launcher tests - copying, verifying, resuming and the startup check

#include <chrono>
#include <thread>

#include "core/install_job.h"
#include "core/install_state.h"
#include "core/probe.h"
#include "fixtures.h"

using namespace eatlead::launcher;

namespace {

struct Setup {
  test::FileMap files;
  DiscManifest manifest;
  fs::path image_path;
  std::unique_ptr<DiscImageSource> image;
};

Setup MakeSetup(const std::string& name, size_t big_size = 3 << 20) {
  Setup s;
  s.files = test::FakeGame(big_size);
  s.manifest = test::ManifestFor(s.files);
  s.image_path = test::TempDir(name + "_src") / "game.iso";
  test::WriteBytes(s.image_path, test::BuildXiso(s.files, 0x20600));
  s.image = std::move(*DiscImageSource::Open(s.image_path));
  return s;
}

InstallReport RunToEnd(InstallJob& job) {
  job.Start();
  while (!job.Finished() && job.State() != JobState::kNeedsDecision) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return job.Report();
}

InstallPlan CopyPlan(Setup& s, const fs::path& target) {
  return {s.image.get(), &s.manifest, target, InstallMode::kCopy,
          "image:" + s.image->RootStamp()};
}

}  // namespace

TEST(install_copies_and_verifies_every_file) {
  Setup s = MakeSetup("copy");
  const fs::path target = test::TempDir("copy_target") / "game";
  InstallJob job(CopyPlan(s, target));
  const InstallReport report = RunToEnd(job);
  CHECK(report.state == JobState::kDone);
  CHECK(report.mismatched.empty() && report.missing.empty());
  CHECK(HasInstallMarker(target));
  CHECK(!fs::exists(target / kJournalName));
  for (const auto& [name, data] : s.files) {
    if (s.manifest.IsSkipped(name)) {
      CHECK(!fs::exists(target / name));  // $SystemUpdate is never installed.
      continue;
    }
    CHECK(test::ReadBytes(target / name) == data);
  }
}

TEST(install_resumes_from_the_journal) {
  Setup s = MakeSetup("resume");
  const fs::path target = test::TempDir("resume_target");
  {
    InstallJob job(CopyPlan(s, target));
    CHECK(RunToEnd(job).state == JobState::kDone);
  }
  // Pretend the copy crashed after the first files: no marker, the journal lists two files, and
  // a later file is missing.
  fs::remove(target / kMarkerName);
  const std::string journal = std::format("eatlead-install 1 {} image:{}\nD Maps/A.map\nD Maps/B.map\n",
                                          s.manifest.Id(), s.image->RootStamp());
  test::WriteBytes(target / kJournalName, {journal.begin(), journal.end()});
  fs::remove(target / "Regions/big.rgn");
  test::WriteBytes(target / "Regions/big.rgn.partial", test::Pattern(100, 1));
  // A file the journal lists as done but that was damaged afterwards is copied again.
  test::WriteBytes(target / "Maps/B.map", {});
  const auto stamp_a = fs::last_write_time(target / "Maps/A.map");
  std::this_thread::sleep_for(std::chrono::milliseconds(20));

  InstallJob job(CopyPlan(s, target));
  const InstallReport report = RunToEnd(job);
  CHECK(report.state == JobState::kDone);
  CHECK(report.resumed);
  CHECK(fs::last_write_time(target / "Maps/A.map") == stamp_a);  // Not copied again.
  CHECK(test::ReadBytes(target / "Regions/big.rgn") == s.files["Regions/big.rgn"]);
  CHECK(test::ReadBytes(target / "Maps/B.map") == s.files["Maps/B.map"]);
  CHECK(!fs::exists(target / "Regions/big.rgn.partial"));
  CHECK(HasInstallMarker(target));
}

TEST(install_journal_from_another_source_is_ignored) {
  Setup s = MakeSetup("other_journal");
  const fs::path target = test::TempDir("other_journal_target");
  test::WriteBytes(target / "Maps/A.map", test::Pattern(10000, 77));  // Wrong content.
  const std::string journal = "eatlead-install 1 test-r1 image:someone-else\nD Maps/A.map\n";
  test::WriteBytes(target / kJournalName, {journal.begin(), journal.end()});
  InstallJob job(CopyPlan(s, target));
  const InstallReport report = RunToEnd(job);
  CHECK(report.state == JobState::kDone);
  CHECK(!report.resumed);
  CHECK(test::ReadBytes(target / "Maps/A.map") == s.files["Maps/A.map"]);
}

TEST(install_cancel_then_resume) {
  Setup s = MakeSetup("cancel", 48 << 20);
  const fs::path target = test::TempDir("cancel_target");
  {
    InstallJob job(CopyPlan(s, target));
    job.Start();
    while (job.BytesDone() == 0 && !job.Finished()) std::this_thread::yield();
    job.Cancel();
    while (!job.Finished()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const InstallReport report = job.Report();
    if (report.state != JobState::kCancelled) {
      std::fprintf(stderr, "  (the copy finished before the cancel landed)\n");
      return;
    }
    CHECK(!HasInstallMarker(target));
    CHECK(FindPartialInstall(target).present);
  }
  InstallJob job(CopyPlan(s, target));
  CHECK(RunToEnd(job).state == JobState::kDone);
  CHECK(test::ReadBytes(target / "Regions/big.rgn") == s.files["Regions/big.rgn"]);
  CHECK(HasInstallMarker(target));
}

TEST(install_reports_mismatches_and_missing_files) {
  Setup s = MakeSetup("mismatch");
  // The manifest expects different content for one file and lists a file the disc doesn't have.
  DiscManifest manifest;
  manifest.SetHeader("test-r1", test::kTitle, "Eat Lead", "default.xex");
  manifest.AddSkip("$SystemUpdate/");
  for (const auto& [name, data] : s.files) {
    if (manifest.IsSkipped(name)) continue;
    const auto hash = name == "Maps/A.map" ? HashXxh3(test::Pattern(10000, 42)) : HashXxh3(data);
    manifest.AddFile({name, data.size(), {hash}});
  }
  manifest.AddFile({"Maps/C.map", 5, {HashXxh3(test::Pattern(5, 1))}});
  const fs::path target = test::TempDir("mismatch_target");
  InstallJob job({s.image.get(), &manifest, target, InstallMode::kCopy, "x"});
  InstallReport report = RunToEnd(job);
  CHECK(report.state == JobState::kNeedsDecision);
  CHECK(report.mismatched == std::vector<std::string>{"Maps/A.map"});
  CHECK(report.missing == std::vector<std::string>{"Maps/C.map"});
  CHECK(!HasInstallMarker(target));
  job.AcceptProblems();
  report = job.Report();
  CHECK(report.state == JobState::kDone);
  CHECK(report.override_accepted);
  CHECK(HasInstallMarker(target));
  const std::string marker = [&] {
    auto bytes = test::ReadBytes(target / kMarkerName);
    return std::string(bytes.begin(), bytes.end());
  }();
  CHECK(marker.find("override 1") != std::string::npos);
}

TEST(install_verify_mode_writes_nothing) {
  Setup s = MakeSetup("verify");
  InstallJob job({s.image.get(), &s.manifest, {}, InstallMode::kVerify, "x"});
  const InstallReport report = RunToEnd(job);
  CHECK(report.state == JobState::kDone);
  CHECK_EQ(report.files, uint64_t(s.manifest.Files().size()));
}

TEST(install_space_needed_counts_what_is_missing) {
  // The refusal itself is tested in test_review.cpp (review_i3_*), with an injected disk.
  Setup s = MakeSetup("space");
  const fs::path target = test::TempDir("space_target");
  const uint64_t largest = s.files["Regions/big.rgn"].size();
  // An empty folder: everything, plus room for the largest file's .partial.
  CHECK_EQ(BytesStillNeeded(CopyPlan(s, target)), s.manifest.TotalBytes() + largest);
  // Files already in place with the right size don't count again.
  test::WriteBytes(target / "Regions/big.rgn", s.files["Regions/big.rgn"]);
  CHECK_EQ(BytesStillNeeded(CopyPlan(s, target)), s.manifest.TotalBytes() - largest + largest);
  // A file of the wrong size does.
  test::WriteBytes(target / "Regions/big.rgn", test::Pattern(10, 1));
  CHECK_EQ(BytesStillNeeded(CopyPlan(s, target)), s.manifest.TotalBytes() + largest);
}

TEST(delete_partial_install_keeps_the_players_files) {
  Setup s = MakeSetup("delete");
  const fs::path target = test::TempDir("delete_target");
  test::WriteBytes(target / "my notes.txt", test::Pattern(10, 1));
  test::WriteBytes(target / "Maps/mine.txt", test::Pattern(10, 2));
  {
    InstallJob job(CopyPlan(s, target));
    CHECK(RunToEnd(job).state == JobState::kDone);
  }
  DeletePartialInstall(target, s.manifest);
  CHECK(fs::exists(target / "my notes.txt"));
  CHECK(fs::exists(target / "Maps/mine.txt"));
  CHECK(!fs::exists(target / "Maps/A.map"));
  CHECK(!fs::exists(target / "Regions"));  // Emptied folders go.
  CHECK(!HasInstallMarker(target));
}

TEST(startup_check) {
  Setup s = MakeSetup("health");
  const fs::path target = test::TempDir("health_target");
  {
    InstallJob job(CopyPlan(s, target));
    CHECK(RunToEnd(job).state == JobState::kDone);
  }
  InstallRecord record;
  record.kind = InstallKind::kCopy;
  record.game_path = target;
  CHECK(CheckInstall(std::nullopt, s.manifest).health == InstallHealth::kNotInstalled);
  CHECK(CheckInstall(record, s.manifest).health == InstallHealth::kOk);

  // install.toml survives a round trip.
  const fs::path record_path = test::TempDir("health_record") / "install.toml";
  record.mismatched = {"a", "b"};
  CHECK(record.Save(record_path).has_value());
  auto loaded = InstallRecord::Load(record_path);
  CHECK(loaded && loaded->game_path == target && loaded->mismatched == record.mismatched);

  // A changed executable, an interrupted copy, a moved folder.
  test::WriteBytes(target / "default.xex", test::FakeXex(test::kTitle, 64 * 1024, 5));
  CHECK(CheckInstall(record, s.manifest).health == InstallHealth::kChanged);
  fs::remove(target / kMarkerName);
  test::WriteBytes(target / kJournalName, {'e', 'a', 't', 'l', 'e', 'a', 'd', '-', 'i', 'n', 's',
                                           't', 'a', 'l', 'l', ' ', '1', ' ', 'x', ' ', 'y', '\n'});
  CHECK(CheckInstall(record, s.manifest).health == InstallHealth::kIncomplete);
  record.game_path = target / "moved";
  CHECK(CheckInstall(record, s.manifest).health == InstallHealth::kGameMissing);

  // Playing from the image: stamped by size and time.
  InstallRecord image_record;
  image_record.kind = InstallKind::kImage;
  image_record.game_path = s.image_path;
  image_record.stamp_size = fs::file_size(s.image_path);
  image_record.stamp_time = FileStamp(s.image_path);
  CHECK(CheckInstall(image_record, s.manifest).health == InstallHealth::kOk);
  image_record.stamp_size += 1;
  CHECK(CheckInstall(image_record, s.manifest).health == InstallHealth::kChanged);
}
