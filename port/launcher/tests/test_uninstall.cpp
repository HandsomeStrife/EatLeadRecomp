// eatlead launcher tests - uninstalling removes only what the wizard copied (review Q4)

#include <chrono>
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
  const std::string result = DeleteInstalledGame(s.paths, s.manifest);
  CHECK(result.find("deleted") != std::string::npos);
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
  DeleteInstalledGame(s.paths, s.manifest);
  CHECK(fs::exists(s.games / "default.xex"));
  // A copy record pointing at a folder without our marker or journal isn't ours either.
  record.kind = InstallKind::kCopy;
  CHECK(record.Save(s.paths.InstallRecord()).has_value());
  fs::remove(s.games / kMarkerName);
  DeleteInstalledGame(s.paths, s.manifest);
  CHECK(fs::exists(s.games / "default.xex"));
}
