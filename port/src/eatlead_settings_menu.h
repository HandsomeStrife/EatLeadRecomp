// eatlead - the PC Settings menu: an ImGui panel styled like the game's menus, over the game,
// driven by the pad (and the keyboard through the keyboard and mouse layer) and the mouse. The
// model is eatlead_settings_menu_logic.h; this side reaches the settings registry, isolates the
// game's input while the panel is open, draws it, captures keys and restarts the app.
// See notes/settings-menu.md.

#pragma once

#include <functional>
#include <string>

#include <rex/result.h>
#include <rex/setting.h>

#include "eatlead_settings_menu_logic.h"
#include "eatlead_strings.h"

namespace rex::hid {
class IInputSystem;
}
namespace rex::kernel {
class TitleRuntime;
}
namespace rex::ui {
class IUISystem;
}

namespace eatlead::settings_menu {

class SettingsMenuSettings final : public rex::SettingOwner {
 public:
  SettingsMenuSettings() : SettingOwner("eatlead_settings_menu") {}

  REX_SETTING(i32, debug_open_after_s, 0,
              "Debug: open the PC Settings menu this many seconds after the front end (title "
              "and menus) loads. 0 = off",
              rex::Range{0, 3600}, rex::kDebugOnly);
  REX_SETTING(i32, debug_ui_stall_ms, 0,
              "Debug: stall the UI thread this many milliseconds, holding the menu's lock, when "
              "the menu turns vibration off (the motor stop must not wait for the UI thread). "
              "0 = off",
              rex::Range{0, 10000}, rex::kDebugOnly);
  REX_SETTING(std::string, debug_ui_commands, "",
              "Debug: 'row:command,command,...'. When the cursor reaches the row (its label key, "
              "such as row.vibration), run the commands together on the UI thread, as one frame "
              "of keyboard input does (up, down, left, right, accept, back, default, alt, "
              "prev_page, next_page). Once per open. Empty = off",
              rex::kDebugOnly);
  REX_SETTING(std::string, debug_report_text, "",
              "Debug: the text the Report a problem dialog's box holds when it opens (headless "
              "runs cannot type)",
              rex::kDebugOnly);
  REX_SETTING(std::string, debug_report_folder, "",
              "Debug: the folder Report a problem saves to instead of the Desktop. Empty = the "
              "Desktop",
              rex::kDebugOnly);
};

SettingsMenuSettings& Settings();

// Saves the config file as the menu does (with the values kept for the next start). Any thread.
void SaveSettings();
// "Report a problem" (a row on the Updates page) asks these to do the work. main.cpp connects them
// to the launcher's report code before the title launches; unset, the dialog says it failed.
struct ReportHooks {
  // Writes the report with this what-happened text into folder (empty: the Desktop), with the
  // fallback folder behind it. Runs on a thread of its own: it can be slow and is never waited for.
  std::function<ReportOutcome(const std::string& description, const std::string& folder)> write;
  // Shows a folder in the file manager. On a thread of its own too.
  std::function<bool(const std::string& folder)> open_folder;
};
void SetReportHooks(ReportHooks hooks);

// The save slot being played (launcher::ConfiguredSaveSlot), for the rollback question: older
// versions have no slots and play Save 1.
void SetSaveSlot(int slot);

// Whether the launcher found a previous version kept to roll back to (launcher::PreviousVersionKept).
// Without one, the Rollback row is hidden.
void SetRollbackAvailable(bool available);

// Whether Recomp Launcher started the game (launcher::StartedByRecompLauncher). Then the Updates page
// shows that the launcher updates the game instead of our updater's rows.
void SetUpdatesByRecompLauncher(bool launcher);

// TitleApp::OnInit (UI thread): the panel's font, and the input system for key capture.
void InitUi(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input);

// TitleApp::OnTitleLaunch, after the other pad filters are added (this one must run last): the
// game's language and the input isolation filter.
rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title);

enum class Origin { kDebug, kOptionsRow, kGameOptions };

// Opens the panel. Any thread. The main menu's and the pause menu's Options rows open it through a
// dialog-op listener that consumes their ShowDialog(DG_Options) op (kGameOptions), as does the "PC
// Settings" row when the game's own Options screen is in use (kOptionsRow);
// eatlead_settings_menu.debug_open_after_s opens it for tests.
void Open(Origin origin);

// Any thread. While open, the game sees no pad input (buttons, triggers, sticks) and the keyboard
// and mouse layer must not move the camera.
bool IsOpen();

// Any thread. A pad button as the player knows it: pad_letter on a pad, or in keyboard and mouse
// mode the first key bound to it (binding: its eatlead_keys name), named in the game's language.
std::string PromptKey(const char* binding, const char* pad_letter);
// Any thread. The game's language (English until the title launches).
Lang Language();

}  // namespace eatlead::settings_menu
