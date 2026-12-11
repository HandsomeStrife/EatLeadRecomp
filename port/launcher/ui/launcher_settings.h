// eatlead launcher - installer and updater options, registered so the PC Settings menu lists them

#pragma once

#include <string>

#include <rex/setting.h>

namespace eatlead::launcher {

class InstallerSettings final : public rex::SettingOwner {
 public:
  InstallerSettings() : SettingOwner("installer") {}

  REX_SETTING(bool, run_wizard, false,
              "Open the install wizard on the next start, to change where the game files are, "
              "reinstall or repair",
              rex::kRequiresRestart);
  REX_SETTING(bool, verify_on_next_start, false,
              "Check every game file against the known-good hashes on the next start (a few "
              "minutes on a hard disk)",
              rex::kRequiresRestart);
};

class UpdaterSettings final : public rex::SettingOwner {
 public:
  UpdaterSettings() : SettingOwner("updater") {}

  REX_SETTING(bool, check_on_startup, true,
              "Check GitHub for a new version when the game starts. Only GitHub is contacted");
  REX_SETTING(std::string, channel, "stable",
              "Which versions to offer: stable releases, or beta test versions too",
              rex::Allowed("stable", "beta"));
  REX_SETTING(i32, check_interval_hours, 6, "Hours to wait between update checks",
              rex::Range{1, 168});
  REX_SETTING(bool, keep_previous_version, true,
              "Keep the previous version after an update, so it can be rolled back");
  REX_SETTING(bool, rollback_on_next_start, false,
              "Go back to the previous version on the next start", rex::kRequiresRestart);
  REX_SETTING(std::string, skipped_version, "", "A version the player chose to skip",
              rex::kDebugOnly);
  REX_SETTING(std::string, feed_url,
              "https://github.com/HandsomeStrife/EatLeadRecomp/releases/latest/download/",
              "Where update.toml is fetched from (https, or file:// for testing)", rex::kDebugOnly,
              rex::kRequiresRestart);
};

/** Test hooks for the "Optimising shaders" screen (precompile_screen.cpp). */
class PrecompileDebugSettings final : public rex::SettingOwner {
 public:
  PrecompileDebugSettings() : SettingOwner("eatlead_debug") {}

  REX_SETTING(i32, precompile_skip_after_ms, 0,
              "Press the shaders screen's Skip this many ms after the title launch, 0 for never "
              "(headless tests)",
              rex::Range{0, 600000}, rex::kDebugOnly);
  REX_SETTING(i32, precompile_screen_hold_ms, 0,
              "Keep the shaders screen drawn this many ms after the title launch, 0 for normal "
              "(input checks on a fast machine)",
              rex::Range{0, 600000}, rex::kDebugOnly);
};

/** Save slots (core/save_slots.h). The slot itself is chosen in the launcher's save picker. */
class SaveSlotSettings final : public rex::SettingOwner {
 public:
  SaveSlotSettings() : SettingOwner("save_slots") {}

  REX_SETTING(bool, choose_on_next_start, false,
              "Show the save picker at the next start, to switch to another save slot or make a new one",
              rex::kRequiresRestart);
  REX_SETTING(std::string, debug_pick, "",
              "Debug: answer the save picker as soon as it shows: a slot number to play, or new for a new "
              "slot (headless tests)",
              rex::kDebugOnly);
  REX_SETTING(std::string, debug_notice, "",
              "Debug: answer the damaged-save notice as soon as it shows: ok to dismiss it, close to close the "
              "program without dismissing it (headless tests)",
              rex::kDebugOnly);
};

InstallerSettings& GetInstallerSettings();
SaveSlotSettings& GetSaveSlotSettings();
PrecompileDebugSettings& GetPrecompileDebugSettings();
UpdaterSettings& GetUpdaterSettings();

}  // namespace eatlead::launcher
