// eatlead - autoplay test harness: runs the script named by eatlead.autoplay (off when empty).
// Pad input goes through the pad filter chain (eatlead_pad.h), keys and the mouse go to the SDK's
// input system as window events (so the keyboard and mouse layer sees them like real ones),
// screenshots come from the frame the game hands to VdSwap. See notes/autoplay.md.

#pragma once

#include <filesystem>

#include <rex/result.h>

namespace rex::hid {
class IInputSystem;
}
namespace rex::ui {
class IUISystem;
}
namespace rex::kernel {
class TitleRuntime;
}

namespace eatlead::autoplay {

// TitleApp::OnInit. `log_root` is where screenshots go (<log_root>/autoplay/<name>.png).
void Init(rex::hid::IInputSystem& input, rex::ui::IUISystem& ui, std::filesystem::path log_root);
// TitleApp::OnTitleLaunch: loads and starts the script when eatlead.autoplay names one.
rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title);
// TitleApp::OnTitleExit: stops the script before the title goes away.
void Stop();
// Any thread: a script is running.
bool Running();

}  // namespace eatlead::autoplay
