// eatlead launcher - uninstall

#include "uninstall.h"

#include <format>

#include "install_job.h"
#include "install_state.h"

namespace eatlead::launcher {

std::string DeleteInstalledGame(const LauncherPaths& paths, const DiscManifest& manifest) {
  auto record = InstallRecord::Load(paths.InstallRecord());
  if (!record) return "no install record: nothing to delete";
  if (record->kind != InstallKind::kCopy) {
    return std::format("the game is the player's own {}: not deleted",
                       record->kind == InstallKind::kImage ? "disc image" : "folder");
  }
  const fs::path& game = record->game_path;
  if (!HasInstallMarker(game) && !FindPartialInstall(game).present) {
    return std::format("{} isn't an install this game made: not deleted", PathToUtf8(game));
  }
  DeletePartialInstall(game, manifest);
  std::error_code ec;
  fs::remove(paths.InstallRecord(), ec);
  return std::format("deleted the game files in {}", PathToUtf8(game));
}

}  // namespace eatlead::launcher
