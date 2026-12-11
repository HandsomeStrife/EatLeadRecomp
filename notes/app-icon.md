# App icon

## What ships (feat/app-icon)

- `release/icon/icon.svg` (48 px and up), `icon-32.svg` (24 and 32 px) and `icon-16.svg` (16 px):
  original artwork, a crosshair around the letters EL drawn from plain shapes (no font, nothing
  from the game). The small sizes are separate drawings on their own pixel grid so they stay sharp.
- `release/icon/eatlead.ico`: 16, 20, 24, 32, 40, 48, 64, 128 and 256 px, committed so a build needs
  no extra tools. Rebuild with `python3 release/icon/make_icon.py` (Pillow plus a Chrome or Chromium
  to draw the SVGs) after changing an SVG, and commit both. `preview.png` is for review only; it is
  not shipped.
- `port/src/eatlead.rc.in` puts the icon in eatlead.exe as icon 1. That one resource covers:
  - Explorer, and the installer's Start menu and desktop shortcuts and uninstall entry, which all
    point at eatlead.exe. An update that replaces the exe brings its icon with it.
  - The window and taskbar button: SDL3 registers its window class with the exe's first icon
    (`SDL_RegisterApp`, `EnumResourceNames(RT_GROUP_ICON)`), and the install wizard and updater are
    ImGui in that same window.
- `setup.iss`: `SetupIconFile` gives EatLeadSetup.exe the same icon.

Tested on the Linux server: the .rc builds through CMake with mingw windres (exe linked, icon 1
loads under Wine) and with clang + llvm-rc (CMake's Windows-Clang path, the one the win-amd64 preset
uses when rc.exe isn't on PATH); changing the .ico rebuilds the resource. Not tested here: rc.exe
from a Visual Studio prompt, and ISCC (Inno Setup is 32-bit and this server's Wine is 64-bit only).

## The game's own icon from the player's disc (feat/disc-icon)

Dan chose this on 2026-12-11: the shortcuts and the window show the title's own icon, taken from
the player's disc on their PC and never shipped. The crosshair icon above stays as the fallback: the
exe file, EatLeadSetup.exe, the uninstall entry, and everything before the game is installed.

The disc's default.xex carries the title's XDBF resource, and its title image (XDBF image 0x8000, a
PNG) is the icon the Xbox dashboard shows. The SDK already decrypts the XEX at start-up:
`TitleRuntime::GetTitleXDBF()` then `IXDBFTitleData::GetIcon()` returns the PNG bytes.

What happens (`port/launcher/ui/disc_icon.cpp`, called from `OnTitleLaunch`):

1. When the title has loaded, the game reads the PNG and wraps it in a one-image .ico (a 22-byte
   header; Windows reads PNG icons): `core/title_icon.cpp`. A title image that isn't a PNG of at most
   256 px and 1 MB is refused and the port's icon stays.
2. With `eatlead_icon.from_disc` on (the default; PC Settings, Display, "Game icon from your disc"),
   a worker thread writes `%LOCALAPPDATA%\EatLeadRecomp\title.ico` only when it is missing or holds
   other bytes, and then looks at the installer's two shortcuts (`{autoprograms}\Eat Lead.lnk` and
   `{autodesktop}\Eat Lead.lnk`, per user). `core/shortcut_icon.cpp` decides per shortcut:
   - it must still start this eatlead.exe (same path, compared as Windows does), or it is left
     alone: a shortcut the player pointed elsewhere, or one for another copy of the game;
   - on: an icon that is the exe's (empty, as Inno makes it, or `eatlead.exe,0`) becomes
     `title.ico,0`; an icon the player chose is left alone; one already on title.ico isn't rewritten;
   - off: only a shortcut on title.ico goes back to `eatlead.exe,0`. Shortcuts the game never changed
     are not touched.
   If title.ico can't be written, shortcuts on it go back to the exe's icon.
3. The window (title bar, Alt+Tab) gets the PNG as its big and small icons (`WM_SETICON`, sized
   for the window's DPI: `core/window_icon.cpp`). Off sends a null icon, so the window shows its
   class icon again, which SDL registers from eatlead.exe's icon 1.
4. Turning the setting off or on in PC Settings applies at once, both ways, to the shortcuts and the
   window. **Not to the taskbar button**, which changes at the next start (below).
5. Uninstall deletes title.ico (and a stray title.ico.tmp) whatever the player answers about saves;
   the shortcuts go with the uninstall anyway.

Not everywhere:
- Portable mode (portable.txt, or an eatlead.toml next to the exe, as dev setups are): no title.ico
  and no shortcut changes, only the window. A portable folder gets zipped up and passed around.
- Linux: the setting isn't registered (so its PC Settings row is hidden); the game only reads the
  image and logs its size. No shortcuts, and no window icon (the port has none of its own there to
  go back to).

**The taskbar button follows at the next start, not at once** (Windows check, 2026-12-11,
notes/wincheck-2026-12-11.md bug 2). Windows takes the button's icon from the Start menu shortcut as
it was when the window appeared, not from `WM_SETICON`, and doesn't look again. So the first start
shows our icon on the button (the shortcut is rewritten about a second after launch), and turning the
setting off leaves the disc icon on the button until the game is restarted. The same happens when the
exe is started directly. The help text and PLAYTEST.md say so.

Not done, and why: the candidate fix is giving the window its own AppUserModel properties
(`SHGetPropertyStoreForWindow`: `PKEY_AppUserModel_ID` plus `RelaunchCommand`,
`RelaunchDisplayNameResource` and `RelaunchIconResource`, as Chrome does per profile). An explicit ID
on the window that the shortcuts don't carry would make the taskbar use the window's icon, but it
would also split the running game from a pinned "Eat Lead" (two buttons) and change what a pin made
from the running game starts. Giving the shortcuts the same ID (Inno `AppUserModelID`) brings the
shortcut icon back into play, with the same staleness. None of that can be tried without Windows, and
it trades a cosmetic delay for a grouping change, so it waits for Dan's call and a Windows session.
The other idea, `ITaskbarList::DeleteTab` then `AddTab` to make the taskbar look again, would most
likely re-read the same shortcut, since the window already sends both `ICON_BIG` and `ICON_SMALL`
(the check saw both set). It is cheap to try on Windows, but this branch doesn't ship it untried.

Limits: until the game window has loaded the title (the install wizard, the shaders screen), the
window shows our icon. The disc image is 64x64, so large Explorer views upscale it. Reinstalling with
EatLeadSetup.exe recreates the shortcuts with our icon until the game next runs. A taskbar pin is a
copy of the shortcut made when pinned, so it keeps whatever icon it had then. Explorer caches icons by
file name, so a changed title.ico (another disc) may show the old picture until that cache refreshes.

Tests: `port/launcher/tests/test_title_icon.cpp` (the .ico bytes, the refusals, writing only when
changed, the shortcut guard and the on/off decisions, and title.ico never reaching a problem report)
were mutation-tested: 23 mutations of the guard, the decision, the wrapper and report.cpp, each caught.
`shortcut_icon_wine_test.sh` builds the Windows code with MinGW and runs it under Wine against the
real shell link object: on, on again, off, off again, a shortcut to another exe left byte for byte,
a missing shortcut. Its window checks need a Wine that can open a window, which this server's can't,
so they run on Windows only.

Checked on Windows on 2026-12-11 (notes/wincheck-2026-12-11.md): 1 failed (a variable named `small`
against rpcndr.h's `#define small char`; renamed, and the Wine test now builds with `-Dsmall=char`), 2,
4 (shortcuts, window), 5-8 and 10 passed; the taskbar in 3 and 4 is the limit above. 9, 11 and 12
were not run. The list as it was:
1. The win-amd64 build compiles and links the three new files (clang-cl; `GetDpiForWindow` needs the
   Windows SDK's default target of Windows 10, which the build doesn't lower).
2. Fresh EatLeadSetup.exe install with the desktop shortcut, then the first start past the wizard:
   the log has `disc icon: 64x64 PNG on the disc`, `wrote title.ico` and one `now shows the disc
   icon` line per shortcut; the Start menu and desktop shortcuts show the disc icon.
3. The title bar, taskbar button and Alt+Tab show the disc icon once the title has loaded.
4. PC Settings, Display, "Game icon from your disc": off puts the crosshair back on both shortcuts,
   the window and the taskbar at once; on brings the disc icon back. The row and help fit in all
   five languages.
5. A second start rewrites nothing (no `wrote` or `now shows` lines).
6. A shortcut renamed, moved, given another target or given an icon of the player's own is left alone.
7. Windowed, borderless and exclusive full screen (and switching between them) keep the window icon.
8. Uninstall, answering No and then Yes to "delete your saves": title.ico is gone both times.
9. An in-game update keeps the shortcuts on the disc icon; reinstalling with Setup shows ours until
   the next start.
10. A problem report made in game has no title.ico.
11. A portable or dev folder (eatlead.toml next to the exe) writes no title.ico and changes no
    shortcut; the window still gets the disc icon.
12. At 150% scaling the taskbar icon looks right.

## Not ours to ship

The icon comes from the player's own disc, is written only on their PC, and is used only to label
their own shortcut and window, which is the same thing the port already does with every other file
on that disc. It must never enter the repo, a release, an update package or a problem report:
`title.ico` is in .gitignore, release.ps1 stages named files only, and report.cpp collects named
settings and updater files plus *.log only (a test checks a title.ico in every folder it reads stays
out). It is the publisher's artwork, so we still must not upload or show it anywhere public,
including screenshots in PRs. Not legal advice, but nothing here redistributes anything.
