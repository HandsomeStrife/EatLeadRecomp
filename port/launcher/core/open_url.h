// eatlead launcher - open a web page in the player's browser, or a folder in the file manager

#pragma once

#include <filesystem>
#include <string>

namespace eatlead::launcher {

/** Opens an https URL with the system browser. Returns false if it couldn't be started. */
bool OpenUrl(const std::string& url);

/**
 * Shows a folder in Explorer (or the desktop's file manager). Only an existing folder, never a file.
 * Doesn't wait for the file manager: true means it was asked to.
 */
bool OpenFolder(const std::filesystem::path& folder);

}  // namespace eatlead::launcher
