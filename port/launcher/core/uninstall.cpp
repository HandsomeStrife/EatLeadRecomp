// eatlead launcher - uninstall

#include "uninstall.h"

#include <format>

#include "install_job.h"
#include "install_state.h"

namespace eatlead::launcher {

DeleteResult DeleteInstalledGame(const LauncherPaths& paths, const DiscManifest& manifest) {
  DeleteResult result;
  auto record = InstallRecord::Load(paths.InstallRecord());
  if (!record) {
    result.outcome = DeleteOutcome::kNoRecord;
    result.log = std::format("no usable install record ({}): nothing deleted", record.error());
    return result;
  }
  result.game = record->game_path;
  if (record->kind != InstallKind::kCopy) {
    result.outcome = DeleteOutcome::kNotACopy;
    result.log = std::format("the game is the player's own {}: not deleted",
                             record->kind == InstallKind::kImage ? "disc image" : "folder");
    return result;
  }
  const fs::path& game = record->game_path;
  if (!HasInstallMarker(game) && !FindPartialInstall(game).present) {
    result.outcome = DeleteOutcome::kNotOurInstall;
    result.log = std::format("{} isn't an install this game made: not deleted", PathToUtf8(game));
    return result;
  }
  result.left = DeletePartialInstall(game, manifest);
  if (result.left > 0) {
    result.outcome = DeleteOutcome::kIncomplete;
    result.log = std::format("{} of the game's files in {} couldn't be deleted", result.left, PathToUtf8(game));
    return result;
  }
  std::error_code ec;
  fs::remove(paths.InstallRecord(), ec);
  result.outcome = DeleteOutcome::kDeleted;
  result.log = std::format("deleted the game files in {}", PathToUtf8(game));
  return result;
}

}  // namespace eatlead::launcher
