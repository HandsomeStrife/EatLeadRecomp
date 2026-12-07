// eatlead launcher - open a web page in the player's browser

#pragma once

#include <string>

namespace eatlead::launcher {

/** Opens an https URL with the system browser. Returns false if it couldn't be started. */
bool OpenUrl(const std::string& url);

}  // namespace eatlead::launcher
