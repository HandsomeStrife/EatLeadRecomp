// eatlead - resume where you left off: at start-up, run the game's own Continue so the player lands
// back at their last checkpoint. See notes/savestate.md section 3.

#pragma once

#include <filesystem>

#include <rex/setting.h>

namespace rex::hid {
class IInputSystem;
}

namespace eatlead::resume {

class ResumeSettings final : public rex::SettingOwner {
 public:
  ResumeSettings() : SettingOwner("eatlead_resume") {}

  REX_SETTING(bool, debug_log, false,
              "Debug: log every save-game op and map load the game's scripts run, with their "
              "fields");
};

ResumeSettings& Settings();

// TitleApp::OnInit: the input (for Shift at start-up).
void Init(rex::hid::IInputSystem& input);
// TitleApp::OnTitleLaunch: starts the walk when eatlead.resume_on_launch is on and a save exists
// in user_root, the folder the title was loaded with (the save slot the launcher settled on).
void OnTitleLaunch(const std::filesystem::path& user_root);

}  // namespace eatlead::resume
