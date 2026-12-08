// eatlead launcher tests - uninstalling removes only what the wizard copied (review Q4)

#include <chrono>
#include <cstdio>
#include <thread>

#include "core/install_job.h"
#include "core/install_state.h"
#include "core/uninstall.h"
#include "fixtures.h"

using namespace eatlead::launcher;

namespace {

struct Setup {
  test::FileMap files = test::FakeGame();
  DiscManifest manifest = test::ManifestFor(files);
  LauncherPaths paths;
  fs::path games;  // A folder the player also keeps other things in.
};

Setup InstallInto(const std::string& name) {
  Setup s;
  const fs::path root = test::TempDir(name);
  s.paths.exe_dir = root / "program";
  s.paths.config_root = root / "config";
  s.paths.local_root = root / "local";
  s.games = root / "Games";
  const fs::path image = root / "src" / "game.iso";
  test::WriteBytes(image, test::BuildXiso(s.files));
  auto source = DiscImageSource::Open(image);
  CHECK(source.has_value());
  // The player picked an empty D:\Games, so the game went straight into it.
  InstallPlan plan{source->get(), &s.manifest, s.games, InstallMode::kCopy, "s"};
  plan.headroom = 0;
  InstallJob job(plan);
  job.Start();
  while (!job.Finished()) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  CHECK(job.State() == JobState::kDone);
  InstallRecord record;
  record.kind = InstallKind::kCopy;
  record.game_path = s.games;
  CHECK(record.Save(s.paths.InstallRecord()).has_value());
  return s;
}

}  // namespace

TEST(uninstall_deletes_only_the_game_files) {
  Setup s = InstallInto("uninstall_decoy");
  // Later the player put other things in the same folder, next to and among the game's files.
  test::WriteBytes(s.games / "Other Game" / "game.exe", test::Pattern(10, 1));
  test::WriteBytes(s.games / "notes.txt", test::Pattern(10, 2));
  test::WriteBytes(s.games / "Maps" / "my-map.txt", test::Pattern(10, 3));
  const DeleteResult result = DeleteInstalledGame(s.paths, s.manifest);
  CHECK(result.outcome == DeleteOutcome::kDeleted && result.ExitCode() == 0);
  CHECK(result.left == 0 && result.game == s.games);
  CHECK(fs::exists(s.games / "Other Game" / "game.exe"));
  CHECK(fs::exists(s.games / "notes.txt"));
  CHECK(fs::exists(s.games / "Maps" / "my-map.txt"));
  CHECK(!fs::exists(s.games / "default.xex"));
  CHECK(!fs::exists(s.games / "Maps" / "A.map"));
  CHECK(!fs::exists(s.games / "Regions"));  // Emptied: removed.
  CHECK(!HasInstallMarker(s.games));
  CHECK(!fs::exists(s.paths.InstallRecord()));
}

TEST(uninstall_never_touches_the_players_own_folder_or_image) {
  Setup s = InstallInto("uninstall_folder");
  InstallRecord record;
  record.kind = InstallKind::kFolder;  // The wizard used the player's extracted folder in place.
  record.game_path = s.games;
  CHECK(record.Save(s.paths.InstallRecord()).has_value());
  CHECK(DeleteInstalledGame(s.paths, s.manifest).outcome == DeleteOutcome::kNotACopy);
  CHECK(fs::exists(s.games / "default.xex"));
  // A copy record pointing at a folder without our marker or journal isn't ours either.
  record.kind = InstallKind::kCopy;
  CHECK(record.Save(s.paths.InstallRecord()).has_value());
  fs::remove(s.games / kMarkerName);
  const DeleteResult refused = DeleteInstalledGame(s.paths, s.manifest);
  CHECK(refused.outcome == DeleteOutcome::kNotOurInstall && refused.ExitCode() != 0);
  CHECK(fs::exists(s.games / "default.xex"));
}

TEST(uninstall_says_when_some_files_couldnt_be_deleted) {
  Setup s = InstallInto("uninstall_partial");
  // Something the game can't delete where one of its files is (a non-empty folder: neither
  // Windows nor Linux removes one with a plain delete, so this fails the same way on both).
  fs::remove(s.games / "Maps" / "A.map");
  test::WriteBytes(s.games / "Maps" / "A.map" / "inside.txt", test::Pattern(10, 4));
  const DeleteResult result = DeleteInstalledGame(s.paths, s.manifest);
  CHECK(result.outcome == DeleteOutcome::kIncomplete && result.ExitCode() == 13);
  CHECK_EQ(result.left, uint64_t{1});
  CHECK(result.game == s.games);
  CHECK(!fs::exists(s.games / "default.xex"));  // the rest went
  // install.toml stays, so the game still knows where its leftovers are.
  CHECK(fs::exists(s.paths.InstallRecord()));
}

TEST(uninstall_counts_files_it_cant_look_at_as_left) {
  Setup s = InstallInto("uninstall_unreadable");
  // A folder the uninstall can't look into (no permissions): its files can't be deleted or even
  // checked, and "can't tell" must not read as "gone".
  const fs::path maps = s.games / "Maps";
  std::error_code ec;
  fs::permissions(maps, fs::perms::none, fs::perm_options::replace, ec);
  // Proved, not assumed: root (or Windows, where these bits don't apply) can still look inside.
  const bool blocked = !ec && (fs::symlink_status(maps / "A.map", ec), ec.value() != 0);
  if (!blocked) {
    fs::permissions(maps, fs::perms::owner_all, fs::perm_options::replace, ec);
    std::fprintf(stderr, "  skipped: this system lets the tests look into a folder without permissions\n");
    return;
  }
  const DeleteResult result = DeleteInstalledGame(s.paths, s.manifest);
  fs::permissions(maps, fs::perms::owner_all, fs::perm_options::replace, ec);
  CHECK(result.outcome == DeleteOutcome::kIncomplete && result.ExitCode() == 13);
  CHECK(result.left >= 2);  // Maps/A.map and Maps/B.map, at least
  CHECK(fs::exists(maps / "A.map"));
  CHECK(fs::exists(s.paths.InstallRecord()));
}

TEST(uninstall_can_be_retried_after_a_partial_delete) {
  Setup s = InstallInto("uninstall_retry");
  fs::remove(s.games / "Maps" / "A.map");
  test::WriteBytes(s.games / "Maps" / "A.map" / "inside.txt", test::Pattern(10, 4));
  CHECK(DeleteInstalledGame(s.paths, s.manifest).outcome == DeleteOutcome::kIncomplete);
  // Still recognisably ours, so the leftovers can be deleted later.
  CHECK(HasInstallMarker(s.games));
  // Whatever held it lets go; the retry finishes the job.
  fs::remove_all(s.games / "Maps" / "A.map");
  const DeleteResult retry = DeleteInstalledGame(s.paths, s.manifest);
  CHECK(retry.outcome == DeleteOutcome::kDeleted && retry.ExitCode() == 0);
  CHECK(!HasInstallMarker(s.games));
  CHECK(!fs::exists(s.games / kJournalName));
  CHECK(!fs::exists(s.paths.InstallRecord()));
}

TEST(uninstall_says_when_there_is_no_install_record) {
  Setup s = InstallInto("uninstall_norecord");
  fs::remove(s.paths.InstallRecord());
  const DeleteResult result = DeleteInstalledGame(s.paths, s.manifest);
  CHECK(result.outcome == DeleteOutcome::kNoRecord && result.ExitCode() == 10);
  CHECK(fs::exists(s.games / "default.xex"));
  test::WriteBytes(s.paths.InstallRecord(), {'[', '['});  // damaged
  CHECK(DeleteInstalledGame(s.paths, s.manifest).outcome == DeleteOutcome::kNoRecord);
  CHECK(fs::exists(s.games / "default.xex"));
}
