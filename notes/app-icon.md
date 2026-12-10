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

## Proposal, not built: the game's own icon from the player's disc

**Feasible.** The disc's default.xex carries the title's XDBF resource, and its title image
(XDBF image 0x8000, a PNG, normally 64x64) is the icon the Xbox dashboard shows. The SDK already
decrypts and decompresses the XEX at start-up and exposes it: `TitleState::GetTitleXDBF()` then
`IXDBFTitleData::GetIcon()` returns those PNG bytes. So no new parsing is needed.

How it would work:

1. Once per install, after the game files are in place and the title has loaded, the game reads
   `GetIcon()`, wraps the PNG in a one-image .ico (a 22-byte header; Windows reads PNG icons) and
   writes it to `%LOCALAPPDATA%\EatLeadRecomp\title.ico`, next to the shader cache. Not into
   `{app}`, so an update or repair never touches it.
2. It points the two shortcuts the installer made (`{autoprograms}\Eat Lead.lnk`, and the desktop
   one if it exists) at that file through `IShellLinkW::SetIconLocation`, and only if they still
   target this eatlead.exe. A shortcut the player moved or renamed is left alone.
3. A setting (default on) switches between the disc icon and ours. Off restores the shortcuts to
   `eatlead.exe,0`.
4. Uninstall: the installer already deletes `%LOCALAPPDATA%\EatLeadRecomp\cache`; title.ico needs
   the same `DelTree`/`DeleteFile`, otherwise it survives the "keep my saves" answer. The shortcuts
   go with the uninstall anyway.

Limits: the window and taskbar icon stay ours (the exe's resource; swapping them at run time with
`WM_SETICON` is possible but the taskbar would show our icon until the game window opens), as do
the uninstall entry and the exe in Explorer. The disc image is 64x64, so big Explorer views upscale
it. Reinstalling with EatLeadSetup.exe recreates the shortcuts with our icon until the game next
runs.

**Consistent with the "user-supplied data only" rule.** The icon comes from the player's own disc,
is written only on their PC, and is used only to label their own shortcut, which is the same thing
the port already does with every other file on that disc. It must never enter the repo, a release,
an update package or a problem report (report.cpp collects named settings and updater files plus *.log only, so title.ico would
stay out of it). It is the publisher's artwork, so we still
must not ship, upload or show it anywhere public, including screenshots in PRs. Not legal advice,
but nothing here redistributes anything.
