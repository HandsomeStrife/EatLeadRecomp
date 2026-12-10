// eatlead - builds the patched menu data behind "Quit Game" / "Quit to Desktop".
// See notes/menu-quit.md (Implementation).

#pragma once

#include <filesystem>
#include <string>

#include <rex/result.h>
#include <rex/types.h>

namespace rex::filesystem {
class IFileSystem;
}

namespace eatlead::quit::data {

// Stream positions (file offsets of a record's type id) of DG_YesNo's answers in the .gam. The
// patch only changes the .gam after them, so they are the retail positions.
inline constexpr u32 kGameYesNoYesHide = 0xA929A4;  // DG_YesNo "Yes": HideDialog(1)
inline constexpr u32 kGameYesNoNoHide = 0xA93B28;   // DG_YesNo "No": HideDialog(0)
// DG_YesNo's switch handler (message 0x1C, the menu_switch sound): its closing Return runs once
// each time the focus moves between YES and NO (they wrap, so every move toggles).
inline constexpr u32 kGameYesNoSwitchReturn = 0xA9232C;
// The pause menu's own Quit (to the main menu) and Restart: ShowDialog(DG_YesNo) positions in the
// retail .gam. The patch moves them by what it inserts before them; see PauseConfirmShift.
inline constexpr u32 kGamePauseQuitShowDialog = 0x262724C;
inline constexpr u32 kGamePauseRestartShowDialog = 0x265E5C8;
// Where PatchGame puts the Quit to Desktop ShowDialog, before the Options edit inserts PC Settings
// ahead of it: Built::pause_show_dialog minus this is how far the pause rows moved.
inline constexpr u32 kGamePauseShowDialogUnshifted = 0x265F680;

// Disc paths (relative, lower case) of the files the patch replaces.
inline constexpr char kFrontEndMap[] = "maps\\ce314ea5f3f1f99e.map";
inline constexpr char kGameData[] = "games\\0000000100000001.gam";

struct Built {
  std::filesystem::path dir;          // root of the patched files, mirrors the disc layout
  u32 main_menu_show_dialog = 0;  // front end map: "Quit Game" ShowDialog(DG_YesNo) position
  u32 pause_show_dialog = 0;      // game data: "Quit to Desktop" ShowDialog(DG_YesNo) position
  u32 options_show_dialog = 0;    // game data: "PC Settings" ShowDialog position, in DG_Options
  bool front_end_patched = true;  // false: the front end map is served from the disc
};

// Reads the retail files through the title's file system (a folder or a disc image), checks that
// every byte the patch touches is what this build expects, and writes the patched copies under
// cache_dir. Reuses an earlier build when its stamp matches. Never writes to the disc. Without
// quit_rows (eatlead_quit.menu_items off) only the PC Settings row is added, so the PC Settings
// menu stays reachable.
rex::Result<Built> Build(rex::filesystem::IFileSystem& fs, const std::filesystem::path& cache_dir,
                         bool quit_rows);

}  // namespace eatlead::quit::data
