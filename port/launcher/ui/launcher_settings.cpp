// eatlead launcher - settings

#include "launcher_settings.h"

namespace eatlead::launcher {

InstallerSettings& GetInstallerSettings() {
  static InstallerSettings settings;
  return settings;
}

UpdaterSettings& GetUpdaterSettings() {
  static UpdaterSettings settings;
  return settings;
}

}  // namespace eatlead::launcher
