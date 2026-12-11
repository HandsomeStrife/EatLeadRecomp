// eatlead launcher - pointing the installer's shortcuts at the disc icon (title_icon.h) and back
//
// C++17 and no other launcher header, so the Windows half builds with an older MinGW too and can
// run under Wine (tests/shortcut_icon_wine_test.sh).

#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace eatlead::launcher {

/** The name release/setup.iss gives both shortcuts ([Icons]: "Eat Lead"). */
inline constexpr wchar_t kShortcutFileName[] = L"Eat Lead.lnk";

/** What the game does to one of the installer's shortcuts. */
enum class ShortcutChange {
  kLeave,          ///< Not ours any more, or already right.
  kSetTitleIcon,   ///< Point its icon at title.ico.
  kRestoreExeIcon  ///< Point its icon back at eatlead.exe,0.
};

/** What a shortcut holds now, as IShellLinkW reports it. */
struct ShortcutState {
  std::filesystem::path target;  ///< GetPath.
  std::filesystem::path icon;    ///< GetIconLocation; empty when it shows its target's icon.
  int icon_index = 0;
};

/**
 * True when a shortcut starts this eatlead.exe: the same path once both are normalised ("." and
 * ".." resolved), compared the way Windows does (ASCII case, either slash). Empty paths never
 * match. A shortcut the player pointed somewhere else, or one for another copy of the game, is
 * not ours.
 */
bool ShortcutTargetsExe(const std::filesystem::path& target, const std::filesystem::path& exe);

/**
 * The change for one shortcut. Only shortcuts that still start this exe are touched. With the
 * disc icon on, an icon that is the exe's (empty, as the installer makes it, or eatlead.exe,0) goes
 * to title.ico; off, it goes back to eatlead.exe,0, but only when it is on title.ico now. So a
 * shortcut the game never changed stays as it is when off, and an icon the player chose stays
 * either way. An empty title_icon (portable mode) changes nothing.
 */
ShortcutChange DecideShortcutChange(const ShortcutState& shortcut, const std::filesystem::path& exe,
                                    const std::filesystem::path& title_icon, bool use_title_icon);

struct ShortcutResult {
  ShortcutChange change = ShortcutChange::kLeave;  ///< What was done (kLeave on an error).
  std::string error;                               ///< Empty when it worked.
};

/** This process's exe. Empty when unknown or not on Windows. */
std::filesystem::path CurrentExePath();

/** The installer's Start menu and desktop shortcuts that exist now. Empty when not on Windows. */
std::vector<std::filesystem::path> InstallerShortcuts();

/**
 * Reads one shortcut and, when DecideShortcutChange says so, sets its icon (title_icon or exe,
 * index 0) and saves it. Initialises COM for the call when the thread hasn't. Windows only; an
 * error elsewhere.
 */
ShortcutResult UpdateShortcutIcon(const std::filesystem::path& shortcut, const std::filesystem::path& exe,
                                  const std::filesystem::path& title_icon, bool use_title_icon);

}  // namespace eatlead::launcher
