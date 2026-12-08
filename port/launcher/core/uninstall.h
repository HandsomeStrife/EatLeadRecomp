// eatlead launcher - removing the installed game files when the program is uninstalled

#pragma once

#include <string>

#include "disc_manifest.h"
#include "paths.h"

namespace eatlead::launcher {

/**
 * The uninstaller's "also delete the installed game files": deletes only what the install wizard
 * copied (the manifest's files, .partial files, the journal and marker, then folders left empty)
 * and install.toml. Only for a copy the wizard made (kind = copy, marker or journal present); a
 * folder or disc image the player pointed the wizard at is never touched, and neither is anything
 * else in the install folder (it may be a folder like D:\Games holding other games).
 * Returns a line for the log.
 */
std::string DeleteInstalledGame(const LauncherPaths& paths, const DiscManifest& manifest);

}  // namespace eatlead::launcher
