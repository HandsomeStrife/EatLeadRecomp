# Installer, updater and release design (2026-12-07)

Status: **DESIGN ONLY. Nothing is implemented yet.** Implementation waits for Dan's go-ahead.
The open decisions for Dan are listed at the end.

## Dan's decisions (fixed inputs)
1. Players download a **pre-built exe from GitHub Releases**, as with Unleashed Recompiled.
2. It must be very easy to use. The player runs the exe and points it at their own ISO.
   The game checks the ISO and installs the files like an install wizard.
3. Updating for patches and fixes must be easy.

## Summary
- **One exe** with three stages before the game starts: finish any pending update, the
  **install wizard** (only when there is no valid install), and the **update prompt** (only when
  an update was found). After those the title launches. A normal start shows no launcher screen
  and goes straight into the game.
- The ReXGlue SDK already supports this. `REX_TITLE_APP_MAIN` with `RunFrame()` is its documented
  way to run an installer before `LaunchTitle()` (`include/rex/app/title_app.h`,
  `docs/site/pages/app/app-lifecycle.md`). The wizard uses the SDK's ImGui dialogs
  (`IUISystem::AddDialog`) and its native file and folder pickers (`ShowFileDialog`, SDL3-backed,
  with `kOpenFile` and `kOpenFolder`).
- **ReXGlue can already mount an ISO directly.** `title.game_root` accepts "Game files folder or
  disc image". `FileSystem::ConfigureStandardMounts` mounts a regular file as a read-only
  `kDiscImage` provider. That provider is `gdfx.cpp`, derived from Xenia's disc_image_device and
  BSD-3 licensed. It memory-maps the image and probes the XGD1, XGD2 and XGD3 partition offsets.
  So "play from the ISO, no copy" is close to free. It still needs a Windows test with a
  full-size ISO.
- Distribution: a **per-user Inno Setup `Setup.exe`** is the recommended download, with a
  **portable zip** of the same files next to it. Neither needs admin rights, which lets the
  updater write to the program folder.
- The updater fetches a small **minisign-signed `update.json`** from the latest release. It
  verifies the signature and SHA-256 hashes, swaps the exe and DLLs by **renaming in place**
  (Windows allows renaming a running exe), restarts, and keeps the previous version for
  **rollback**. It never touches game data.
- Releases are built on Dan's PC (or this box, see open decision 5) by one script. The script
  builds, audits, packages, signs, and creates a **draft** GitHub release with `gh`. Dan then
  publishes it by hand. CI never sees the XEX.
- **No shader pop-in on first play (section 10).**
  - Each release ships the **pipeline description list** (`.xpso`). It holds render state and
    shader hashes, no game bytes.
  - It also ships a **shader recipe**: where each shader's microcode sits in the player's own game
    files, plus an XOR delta for the vertex-fetch words that Xbox D3D patches.
  - The installer rebuilds the shader cache (`.xsh`) from the player's disc. A progress screen
    ("Optimising shaders") covers the driver compile on first launch, after updates, and after
    GPU, driver or graphics-setting changes.

## What Unleashed Recompiled does (studied at hedge-dev/UnleashedRecomp, shallow clone, read only)
UR is **GPL-3.0**, so none of its code is copied. These are design references only.
- **Wizard** (`ui/installer_wizard.cpp`, custom ImGui): language, introduction, game + title update,
  DLC, space check, installing, then succeeded or failed. Sources are "Add Files" (ISO, STFS)
  or "Add Folder" (extracted). It uses nativefiledialog-extended. It has no disc-drive option and
  sends users to dumping guides instead.
- **Validation:** XXH3-64 per file. Several accepted hashes per file (for regions). Generated C++
  tables made by `tools/fshasher` (public domain). A mismatch shows "File X did not match any of
  the known hashes" and returns to the source page. No separate title-ID check.
- **Extraction:** its own XDVDFS and STFS readers, derived from Xenia. Reads straight from the
  memory-mapped ISO, hashes each file in memory, then writes it.
- **Progress, cancel, crash safety:** byte-based progress and an atomic cancel flag. Cancel or
  failure **rolls back** (deletes everything). There is **no resume**. Validation files
  (`default.xex`) are written last, so a crash leaves a detectably incomplete install.
  Free space is checked with `std::filesystem::space`.
- **Install detection:** at startup it checks that the key files exist. No marker file and no
  startup hash. `--install-check` hashes everything on request.
- **Paths:** game data next to the exe. Saves and config in `%APPDATA%\UnleashedRecomp`.
  `portable.txt` next to the exe puts everything in the exe folder.
- **Updates: notify only.** It calls `GET api.github.com/repos/.../releases/latest` with curl
  (at most every 6 hours), compares `tag_name`, shows a prompt at the title screen, and opens the
  releases page. No download, no signatures. Users copy the new zip over the old one.
- **Distribution:** a loose folder or zip with the exe plus `D3D12Core.dll`, `dxcompiler.dll` and
  `dxil.dll`. Nothing about VC++ redist, SmartScreen or signing.

We take the same overall model. We improve on it with resume, a clearer wrong-disc diagnosis,
no-copy ISO mode, and a real in-app updater with signatures and rollback.

## 1. Files and folders

| What | Setup.exe install | Portable zip (`portable.txt` next to the exe) |
|-|-|-|
| Program (exe, DLLs, `fixes/`) | `%LOCALAPPDATA%\Programs\EatLeadRecomp\` | wherever it was unzipped |
| Game data (extracted disc) | default `<program>\game\`, chosen in the wizard | default `<exe dir>\game\` |
| Settings `eatlead.toml`, install record `install.toml` | `%APPDATA%\EatLeadRecomp\` | `<exe dir>\` |
| Saves and profile (`app.user_root`) | `%APPDATA%\EatLeadRecomp\user\` | `<exe dir>\user\` |
| Shader cache, logs, crash dumps | `%LOCALAPPDATA%\EatLeadRecomp\{cache,logs}\` | `<exe dir>\{cache,logs}\` |
| Update staging and rollback copy | `%LOCALAPPDATA%\EatLeadRecomp\updates\` | `<exe dir>\updates\` |
| User mods | `%APPDATA%\EatLeadRecomp\mods\` | `<exe dir>\mods\` |

- **Pitfall in the SDK default:** `platform::GetAppRoot` returns the **exe folder whenever it is
  writable**, and only otherwise `%APPDATA%\<name>`. A per-user install is writable, so by default
  saves and config would land in the program folder. An update or uninstall could then delete
  them. `OnConfigure` must set `app.root`, `app.user_root`, `app.cache_root` and `app.log_root`
  to the paths above unless `portable.txt` exists. App.cpp sets `app.root` at the title layer
  before `OnConfigure`, so overriding it there works.
- **Saves survive updates:** the updater only writes files listed in the signed manifest under the
  program folder, and never under `game\`, `user\`, `mods\` or AppData. Roaming AppData also
  survives an uninstall unless the player ticks "also delete saves".
- `install.toml` is written only by the wizard. It records the game path, the mode (`folder` or
  `iso`), the manifest ID, the installed file count and bytes, and the date. The wizard then sets
  `title.game_root` from it. **A `--title.game_root=` on the command line wins and skips the wizard
  entirely.** This keeps the current dev and Windows-PC launch commands working unchanged.
- Config and save schema carry a `version` key, so a later release can migrate them
  (`updater.min_from` in the manifest covers the rare release that can't).
- Path limits are no concern. The longest game path is 39 characters, and the largest file is
  166 MB, so FAT32 and exFAT targets work. Network drives get a warning (slow and unreliable).

## 2. Startup sequence
```
main (REX_TITLE_APP_MAIN)
  Init()                               settings, window, D3D12, UI
  FinishPendingUpdate()                journal in updates\ -> complete or roll back (section 5)
  if --title.game_root given           -> launch (dev mode, nothing else runs)
  CheckInstall()                       install.toml + marker + default.xex quick check
     ok        -> skip
     missing   -> wizard
     broken    -> wizard on the "Repair / Locate" page
  if a cached update result is newer and not skipped -> update prompt
  start a background update check for next time (opt-out)
  LaunchTitle(); Run()
```
- `CheckInstall` is fast, a few milliseconds on an SSD:
  - `install.toml` exists, and the game path exists.
  - The completion marker `<game>\.eatlead-installed` names the current manifest ID.
  - `default.xex` has the expected size and XXH3 hash (4.7 MB).
  - In ISO mode, the ISO still exists with the same size and mtime.
- Full verification runs on request, from a "Verify game files" button in the PC settings overlay
  and from `--verify`. It also runs when the title exits with `TitleExitReason::kTitleDataError`:
  the existing "could not read its data" prompt gets a **Verify game files** button.

## 3. The install wizard

### 3.1 Pages
Built from ImGui dialogs, using the SDK's style. Controller, keyboard and mouse all work, though the
native file picker needs a mouse. English only in v1.

1. **Welcome.** "Eat Lead needs the files from your own Xbox 360 disc."
   - Buttons: **Choose ISO file…**, **Choose extracted folder…**, and **How do I get these files?**
     (opens `docs/dumping.md` on GitHub).
   - Drag and drop of an `.iso` onto the window is a cheap extra if SDL3 exposes it.
2. **Checking** (1-3 s). Identifies the source (section 3.3). On failure it shows a specific
   message and stays on Welcome.
3. **Options.**
   - Install location: default plus **Change…**.
   - Space needed and free space. **Next** stays disabled while space is short, with a
     "Choose another location" hint.
   - For ISO sources, an advanced tick box: **Play directly from the ISO (no copy, the ISO must
     stay where it is)**. Off by default (section 4).
   - For folder sources: **Use this folder where it is** (default) or **Copy into the install
     location**.
4. **Installing.**
   - Shows a byte-based progress bar, files done of the total, the current file, MB/s, an ETA,
     and **Cancel**.
   - Cancel asks for confirmation. It keeps the finished files, and the next start offers
     **Resume** or **Start over / delete partial files**.
   - Closing the window mid-install is treated as Cancel.
5. **Done.**
   - Shows "Installed and verified", a tick box "Check for updates when the game starts"
     (default on, section 5.1), and **Play**.

### 3.2 Sources
- **ISO file.** Supported layouts:
  - A full Redump-style XGD2 image (Dan's is 7,835,492,352 bytes).
  - A trimmed game-partition XISO from extract-xiso, or a GDFX image at any of the five standard
    offsets. Detection is shared with ReXGlue's `gdfx.cpp`.
- **Extracted folder:** any folder containing `default.xex`.
- **Disc drive:** **not offered as its own option.** A standard PC DVD drive cannot read the 360
  game partition. It only sees the small video partition that says "This disc must be played on
  Xbox 360". Anyone with a flashed or Kreon drive can still choose the drive letter as a folder.
  The wizard recognises the video-only case and explains it (section 3.3).
- **Not supported in v1:** Games on Demand / STFS packages, title updates and archives. If Eat
  Lead has a title update, it changes the XEX, and our exe is compiled from the base XEX, so a
  TU can't apply anyway.

### 3.3 Identification and validation
**Known-good manifest.** For title `445007EB` the manifest lists every installed file's
relative path, size and **XXH3-128** hash, with several accepted hashes per file if more dumps
turn up.
- It is generated by a small tool, `tools/scripts/disc_manifest.py` (folder or ISO in, TOML out).
- It is committed as `port/data/disc_445007EB.toml`. Hashes, names and sizes only, **never game
  bytes**.
- At build time it is compiled into the exe as a generated header.
- XXH3 is already vendored in the SDK (`thirdparty/xxHash`) and is many times faster than
  SHA-256, which matters for verify and no-copy mode. These hashes protect against corruption,
  not attackers. Release artifacts use SHA-256 (section 5).
- Dan's disc gives 11,266 files and 5,885,225,735 bytes. `$SystemUpdate/` (7 MB, Microsoft
  console firmware) is **not installed** and not in the manifest.
- New good dumps are added from a hash-only report (`--hash-report` writes paths, sizes and hashes
  to a text file). Players can attach that to a GitHub issue.

**Checks, in order, and the message for each failure.**

| Condition | How it's detected | Message (short form) |
|-|-|-|
| Compressed archive (.zip/.7z/.rar) | extension or magic | "Extract the archive first, then choose the .iso inside." |
| PS3 version (ISO) | ISO9660 `CD001` at 0x8000, volume ID `PS3VOLUME`, or `PS3_DISC.SFB` / `PS3_GAME/` in the root | "This is the **PlayStation 3** version of Eat Lead. This port needs the **Xbox 360** disc." |
| PS3 version (folder or PSN) | `PS3_GAME\PARAM.SFO`, `USRDIR\EBOOT.BIN`, `.pkg` | the same |
| 360 video partition only (ripped in a PC drive) | ISO9660/UDF, no XDVDFS magic at any offset, small size | "This only contains the disc's video partition. A normal PC drive can't read Xbox 360 games. See How do I get these files?" |
| Not a disc image at all | no XDVDFS magic, no ISO9660 | "This isn't an Xbox 360 disc image." |
| Original Xbox disc | XDVDFS with `default.xbe`, no `default.xex` | "This is an original Xbox disc, not Xbox 360." |
| STFS package | `CON ` / `LIVE` / `PIRS` magic | "This is an Xbox 360 download package. This port needs the disc version." |
| Different 360 game | `default.xex` title ID (XEX2 execution-info header) ≠ `445007EB` | "This is a different Xbox 360 game (title ID XXXXXXXX). You need Eat Lead: The Return of Matt Hazard." |
| Eat Lead, unknown XEX | title ID matches, `default.xex` hash unknown | "This is Eat Lead, but a version this release doesn't support (another region or a modified copy). Please report it with the hash report." |
| Truncated ISO | file extents past the end of the image | "The ISO is incomplete (got X GB, expected at least Y GB). Re-download or re-dump it." |
| Data file mismatch or missing | per-file hash during install or verify | the list of bad files, plus **Retry** and **Install anyway (unsupported)** |

- **An unknown `default.xex` is a hard stop.** The exe is recompiled from exactly that XEX, so a
  different one cannot work. **Data file mismatches are a warning with an override** (see open
  decision 3). A hard stop there would block players with a slightly different but working
  pressing. The override is logged and recorded in `install.toml`, so bug reports show it.
- The title-ID and hash checks run against `default.xex` read from the source **before** any copy.
  A wrong disc is rejected in about a second, not after 5 GB.

### 3.4 Extraction (XDVDFS straight from the ISO)
- **Reader:** we write our own small XDVDFS reader of about 250 lines in the port. It covers the
  volume descriptor at sector 32 of the game partition and the binary-tree directory entries.
  - It is written from the public format description and checked against ReXGlue's `gdfx.cpp`.
    That file is BSD-3 (SDK copyright, Xenia-derived), so copying parts of it with attribution is
    also allowed. Its parser is in `src/filesystem`, which is not public API, so we can't simply
    call it.
  - **extract-xiso** (`tools/extract-xiso`) has a modified BSD licence. Redistribution must keep
    the in@fishtank.com notice. It is permissive but not needed.
  - **UR's readers** are inside a GPL-3 repo. Do not copy them.
- **Order:** collect all file extents, then **sort by start sector** and read the ISO sequentially.
  This is fastest on HDDs and USB drives.
- **I/O:** 4 MB chunks on a worker thread. Each chunk is hashed (XXH3 streaming) and written to
  `<file>.partial`. At the end of a file the hash is compared, and only then is the file renamed
  to its real name. The UI thread polls atomic counters.
- **Cancel:** an atomic flag is checked between chunks, so it takes effect in under 100 ms. The
  current `.partial` is deleted.
- **Resume:** a journal `<game>\.eatlead-install.json` holds the manifest ID, the source
  identity (path, size, mtime, and a hash of the root directory sector) and the completed files.
  It is rewritten atomically (temp file plus rename) every 50 files and on cancel.
  - On resume, completed files are skipped after a size check. Stray `.partial` files are deleted.
  - A changed source (different ISO) means starting over.
  - **`default.xex` is written last**, and the completion marker `.eatlead-installed` after it.
    The install counts as valid only once the marker exists. UR uses the same trick.
- **Disk space:** required = manifest bytes − bytes already done + 1 GiB headroom for the shader
  cache and saves. Free space comes from `GetDiskFreeSpaceExW` on the target volume, and is
  checked again just before starting.
- **Error handling:**
  - Write failures (disk full, permissions, AV lock) stop with the path and the OS message.
    **Retry** resumes.
  - Install locations under `Program Files`, or anywhere not writable, are refused up front with
    a suggestion.
- A folder source is handled the same way, as a copy or as verify-only when used in place.

## 4. No-copy mode (mount the ISO directly)
- It works today. `title.game_root=<path to .iso>` mounts the image read-only through the SDK's
  `kDiscImage` provider (memory-mapped).
- **Pros:**
  - 0 extra bytes on disk. The extracted game is 5.5 GiB, the ISO 7.3 GiB.
  - Setup is instant after verification.
- **Cons:**
  - The ISO must stay where it is. If it moves or the drive is missing, `CheckInstall` opens the
    wizard on **Locate ISO…**.
  - It needs the future mods/fixes overlay to work over a container mount too.
  - It is untested on Windows with a full-size image.
- Verification in this mode hashes the files through the same reader, about a minute on an SSD.
  It also runs on the first launch.
- **Spike before committing (section 9):**
  - Boot Dan's 7.8 GB ISO via `game_root` on Windows.
  - Compare load times with the extracted folder.
  - Check memory and commit charge from mapping the whole image.
  - Play through one level transition.
- Recommendation: offer it as the advanced tick box, with extraction as the default. Extraction
  is the well-trodden path and is what all our testing uses.

## 5. The updater
*Rewritten to match the code after the updater security review (`notes/review-updater.md`). Code:
`port/launcher/updater/`, startup flow in `port/launcher/ui/update_flow.cpp`.*

### 5.1 Check
- **Settings:**
  - `updater.check_on_startup` (default on; the wizard's Done page has the tick box)
  - `updater.channel` (`stable` or `beta`), `updater.check_interval_hours` (6)
  - `updater.keep_previous_version`, `updater.rollback_on_next_start`
  - `updater.skipped_version` and `updater.feed_url` (debug only)
- **Feeds:** `update.toml` plus `update.toml.minisig`, fetched from a folder URL.
  - **Stable:** `https://github.com/HandsomeStrife/EatLeadRecomp/releases/latest/download/`.
    This is GitHub's redirect to the newest non-prerelease, with no API call and no JSON.
  - **Beta / playtest:** a fixed prerelease named `beta-channel`, whose `update.toml` the release
    script replaces.
  - A build on the beta channel, **or any prerelease build** (playtest builds are prereleases),
    checks both feeds and takes the newer release. GitHub's `latest` link skips prereleases, so
    playtesters would otherwise never be offered an update.
- **Transport:** WinHTTP on Windows (system TLS and proxy, https only, no https→http redirects,
  status 200 only); `file://` for tests. Linux builds have no https updater.
- **When:**
  - Not at startup. The check runs on a detached background thread once the title has launched,
    at most every `check_interval_hours`, and only when `check_on_startup` is on.
  - The result goes to `<program>/.update/check.toml`.
  - **The next start** offers it before the title, with **Update**, **Later** and **Skip this
    version**, and the release notes.
  - No cached offer is shown while `check_on_startup` is off (V3).
  - Dev mode (`--title.game_root`) skips the updater entirely.
- **Fails closed:**
  - **No release key compiled in:** `release/minisign.pub` is missing, so the key is all zero and
    every check is refused.
  - **No valid version:** CMake refuses a malformed `EATLEAD_VERSION`, and a check is refused when
    the version reads as 0.0.0 (V6).

### 5.2 Verify
- **`update.toml`** (TOML, schema 1) carries:
  - `version`, `channel`, `released`, `min_from` and `notes`
  - `[package]`: `url`, `size`, `sha256`
  - `[[file]]` entries: `path`, `size`, `sha256`
  - `[remove] paths`
- **Signature:** minisign Ed25519, prehashed (`ED`) or legacy (`Ed`), checked with Monocypher,
  together with the trusted-comment signature.
  - The key is compiled in from `release/minisign.pub` and must be made with `minisign -G -E`.
    minisign 2.x defaults to SLH-DSA keys, which this code doesn't read; `release.ps1` checks.
  - The signature is checked over the fetched bytes before they are parsed. The trusted comment
    is not compared to the manifest: the version check uses the signed TOML itself.
- **Checks before anything is downloaded:**
  - `version` > the current version (this blocks replays) and `min_from` ≤ the current version.
  - Prereleases only on the beta channel or for prerelease builds.
  - The package URL is a bare name next to `update.toml`, or `https://github.com/...`. GitHub's
    CDN is reached by redirect.
  - Every file and remove path passes `IsAllowedUpdatePath`:
    - relative, with every part `IsSafeName` (no device names, trailing dots or Windows-invalid
      characters)
    - no `~<digit>` 8.3 short names (V7)
    - not under `game/`, `user/`, `mods/`, `cache/`, `logs/`, `updates/` or `.update/`, and not
      `eatlead.toml`, `install.toml` or `portable.txt`
- **Download:**
  - The zip goes to `.update/download/<version>.zip`. It **restarts from zero** (no HTTP Range;
    packages are about 15 MB) and is capped at the signed size.
  - **SHA-256** (in-tree, not BCrypt) and size must match the signed values before miniz ever
    parses the zip. A same-size zip with other bytes is refused (V2 test).
  - Only entries listed in the manifest are extracted, each into
    `.update/staged/<version>/<manifest path>`. Each file's SHA-256 and size are checked, and the
    POSIX execute bit is kept.
- **SmartScreen:** files the updater downloads get no Mark-of-the-Web, so this signature check is
  the only gate on what runs.

### 5.3 Apply (rename swap with a write-ahead journal, no helper)
Windows lets a process rename its own running exe and DLLs on the same volume, and everything lives
in `<program>/.update/`, so every move is a rename.
1. **Start:** remove the previous backup (one version is kept), and write `journal.toml` with state
   `swapping`.
2. **For each changed file:**
   1. **Re-hash the staged file**, size and SHA-256 (V5).
   2. **Append the step** (`replace`, `add` or `remove`) to the journal and sync it.
   3. Only then make the moves: the current file to `.update/backup/`, then the staged file into
      place.
   - Files whose SHA-256 already matches are skipped.
3. **Any failure:** undo the recorded steps in reverse. Then state `rolled_back`, and the old
   version keeps running.
4. State `swapped`. The launcher restarts the program with the same arguments, minus one-shot
   flags. The exe path is captured before the swap, because Linux's `/proc/self/exe` follows the
   rename.
5. **Undo is idempotent from any half-done state:**
   - If a step's backup exists, it goes back over whatever is at the target.
   - If there's no backup, the old file never left, so it's left alone.
   - An `add` just removes the new file.
   - A power cut after *any* single move therefore recovers to a complete old version at the next
     start (`FinishPending` reports `kRecovered`). There's a test that cuts after each move (V1).
- **The "Update" button** runs `DownloadAndApply` on a worker:
  - Closing the window cancels the download.
  - A swap is never started after a cancel, and one that has started always finishes.
  - The game is only restarted if the window is still open (V4).
- **A folder the game can't write to** (for example Program Files): the offer becomes **Open the
  download page**. There's no automatic Setup.exe with UAC.

### 5.4 Rollback
- The first start of the new version moves `swapped` to `verifying`, and each start counts a boot.
- After **60 seconds from `LaunchTitle`** the health timer marks it `done`. Staging and the
  download are cleaned up; the backup is kept unless `keep_previous_version` is off.
  - A version that crashes later (say, at the first level) is still marked healthy. The manual
    rollback covers that.
- **Three starts without reaching `done`** offer "Version X didn't start properly. Go back to Y?".
  "Keep" marks it healthy, so the question isn't repeated.
- `updater.rollback_on_next_start` (in the settings menu) runs the same idempotent undo from the
  backup, then restarts.
- Rollback is local only: the server never offers an older version.
- **Re-review needed:** the write-ahead journal and its undo are new code. The review asked for a
  second look after V1.

### 5.5 Mods and fixes folder
- **`<program>\fixes\`**: official data fixes, owned and replaced by the updater.
- **`mods\<name>\`**: in user AppData, enabled by a list in `eatlead.toml`.
- Order: user mods, then official fixes, then game data. The first file found wins.
- **Mechanism:** the SDK mounts `game:` from one provider and has no union/overlay provider.
  Either we add a layered provider upstream in ReXGlue, or we redirect at the guest file-open
  path in a hook. Decide when the first real data fix exists. The folder layout is reserved now,
  so updates and uninstall already handle it.
- Fixes that change an existing game file ship as small binary patches. They are applied at
  install or update time to the hash-verified original, and the output goes into `fixes\`. The
  original game folder is never modified, and no game bytes are shipped.

## 6. Distribution

### 6.1 Release assets (per version)
| Asset | Purpose |
|-|-|
| `EatLeadRecomp-0.3.0-Setup.exe` | The recommended download. Per-user Inno Setup installer |
| `EatLeadRecomp-0.3.0-win-x64.zip` | Portable. Contains `portable.txt`. Also the updater's package |
| `update.json`, `update.json.minisig` | The signed update manifest |
| `SHA256SUMS`, `SHA256SUMS.minisig` | For people verifying by hand |

### 6.2 Setup.exe (Inno Setup 6)
- **Why Inno Setup:** it is free (permissive Inno Setup licence), widely used, scriptable from the
  command line (`ISCC.exe`), and per-user installs are simple. MSIX needs signing and sandboxes
  file access. WiX is heavier for no gain here.
- **Install settings:**
  - Per user: `PrivilegesRequired=lowest`, `DefaultDirName={localappdata}\Programs\EatLeadRecomp`.
  - **No UAC prompt, ever**, so the updater can write to the folder.
  - Start Menu shortcut, optional desktop shortcut, "Launch Eat Lead" on the last page.
  - A fixed `AppId`, so installing a newer Setup over the old one upgrades in place.
- **Setup does not do the disc install.** The game exe does that on first run (Dan's decision).
  Setup is only about 40-60 MB of program files.
- **Uninstaller:** a custom page with two tick boxes:
  - "Also delete the installed game files (5.5 GB)". It reads the path from `install.toml` and
    only removes folders that contain our marker.
  - "Also delete saves and settings" (default **off**).

### 6.3 Runtime prerequisites
- **VC++ runtime:** the SDK builds the DLL modules (`rexbase`, `rexgpu`, `rexapp`, …) with the
  dynamic CRT, so the exe needs `vcruntime140.dll`, `vcruntime140_1.dll` and `msvcp140.dll`.
  - Static CRT (`/MT`) is not an option across those DLL boundaries.
  - **Ship them app-local** next to the exe, copied from VS 2026's
    `VC\Redist\MSVC\<ver>\x64\Microsoft.VC*.CRT`. This is allowed under the VS redistributable
    terms, works for the zip as well, and needs no admin vc_redist install.
  - The UCRT is part of Windows 10/11.
- **Other files:**
  - D3D12 needs Windows 10 1909+ and a D3D12-capable GPU. Vulkan is the fallback via
    `gpu.driver`.
  - `dxcompiler.dll` is optional. The SDK only uses it for shader disassembly.
  - SDL3 and the SDK DLLs come from the build folder.
  - **Ship SDL's `gamecontrollerdb.txt`** (zlib licence). windows.md shows it is missing today.
- **Release check:** the release script reads the import tables of every PE file it ships. Any
  DLL that is neither shipped nor a known Windows system DLL **fails the release**. This catches a
  missing runtime before players do.
- Minimum requirements go in the README: Windows 10 1909+ x64 or Windows 11, a D3D12 GPU, about
  6.5 GB free for the extracted install.

### 6.4 SmartScreen and code signing
- **Unsigned (the default):**
  - The downloaded `Setup.exe`, and an exe from an Explorer-extracted zip, carry Mark-of-the-Web.
  - SmartScreen then shows "Windows protected your PC" until the file builds reputation. The
    player must click **More info → Run anyway**.
  - Unsigned reputation is per file hash, so it **resets with every release**.
  - AV false positives are also likely for an unsigned exe that downloads and replaces itself.
    Each release can be submitted to Microsoft's WDSI portal.
  - The in-app updater avoids SmartScreen entirely for updates (no MOTW, see 5.2), so the friction
    is mainly on the first install.
- **Signed:**
  - Reputation builds on the certificate across releases, and warnings fade after enough
    downloads.
  - EV certificates no longer skip the reputation stage.
  - **Every option shows a real legal identity as the publisher**, which ties Dan's name to a
    binary built from recompiled game code. That is worth thinking about.
- **Options** (**not verified this session**; check prices and terms when deciding):
  - **Azure Artifact Signing** (formerly Trusted Signing): about US$10/month. Individual
    eligibility has been limited by country. Check whether the UK qualifies.
  - **Certum Open Source Code Signing:** an individual OV certificate for OSS developers, about
    €50-100/year. Cloud or smart-card key.
  - **SignPath Foundation** (free for OSS) is **ruled out**. It signs only builds made by trusted
    CI from public source, and our build needs the XEX.
- **Recommendation:** launch **unsigned**. README and release notes get a screenshot of the
  "More info → Run anyway" step. Revisit after the first releases if the friction or AV flags
  hurt. This is open decision 2.

## 7. Release process
CI (GitHub Actions) **never sees the XEX or disc.** CI may run:
- unit tests that don't need generated code: the XDVDFS reader against a tiny synthetic XISO built
  in the test, manifest parsing, minisign verification with good/bad/tampered vectors, semver
  compare, the update path allow-list, the journal state machine
- formatting and docs checks
Real builds happen locally.

`release/release.ps1 -Version 0.3.0` on the Windows PC, run by Dan. A Linux cross-build is possible
later (open decision 5).
1. **Preflight:**
   - Clean git tree on `main`, and the tag doesn't exist yet.
   - `CHANGELOG.md` has a `## [0.3.0]` section.
   - The local `default.xex` SHA-256 matches the expected value (DB6D54B1…8A66), so we never
     release a build from another XEX.
2. **Clean build** in a fresh build folder (Release). The version and git hash are injected into
   a version header and a `VERSIONINFO` resource, so Explorer shows the version.
3. **Smoke test (optional switch):** run the built exe with `--smoke-test`. It boots to the title
   loop, exits 0 after N frames, and needs an interactive desktop.
4. **Stage:** the exe, SDK and SDL DLLs, app-local CRT, `gamecontrollerdb.txt`, `LICENSE`,
   `THIRD_PARTY_NOTICES.txt` (ReXGlue/Xenia BSD, SDL zlib, ImGui MIT, FFmpeg LGPL, Monocypher, …),
   `README.txt` and `fixes\`.
4b. **Audits (any failure aborts):**
   - **Imports:** every imported DLL is shipped or is a Windows system DLL.
   - **Content:** no `.xex`, `.iso`, `.rgn` or `.pdb`, no file over a size cap, and **no staged
     file whose XXH3 matches any entry in the disc manifest**.
   - The file list matches the previous release, apart from an explicit diff the script prints.
5. **Package:** the zip (with `portable.txt`), then `ISCC` builds `Setup.exe` from the same staged
   files. If signing is chosen later, `signtool` signs the exe, DLLs and Setup before hashing.
6. **Manifest:** generate `update.json` (per-file SHA-256, zip SHA-256, notes from CHANGELOG) and
   `SHA256SUMS`.
7. **Sign:** `minisign -S` on `update.json` and `SHA256SUMS`, with the version in the trusted
   comment.
   - The secret key is password-protected and stays only on Dan's machine plus an offline backup.
   - The script asks for the password, so a release can't be cut unattended.
8. **Archive privately:** PDBs, the map file and build logs go to `D:\matt-hazard\releases\<ver>\`
   for crash-dump symbolication. **Never uploaded.**
9. **Publish as draft:** `git tag -s v0.3.0`, then `gh release create v0.3.0 --draft
   --notes-file <section>` with the assets. Add `--prerelease` for beta versions.
   - Dan downloads the draft's Setup.exe on a clean Windows user account and checks install,
     update from the previous version, and rollback.
   - Then **he** publishes the release and pushes the tag.
- **Key rotation:** `update.json` may carry `next_key`, signed by the current key. If the key is
  ever lost, players must download a new release by hand. That is the one unavoidable manual step.

### 7.1 Versioning and changelog
- **SemVer, `0.x.y` until 1.0.**
  - 1.0 means the full game is completable, and the installer and updater have been through a few
    releases.
  - Minor versions are features (KBM, settings menu). Patch versions are fixes.
  - Betas are `0.4.0-beta.1`, published as GitHub prereleases. Only the beta channel sees them.
- `CHANGELOG.md` in Keep a Changelog format (Added / Changed / Fixed). The release script requires
  the section, which becomes the GitHub release body and `update.json` `notes`. The update prompt
  shows it.
- The version appears in the log header and the settings overlay. The full version and git hash
  are in `--version`.

## 8. Code layout (when implementing)
- `port/src/launcher/`:
  - `install_check`, `wizard` (the ImGui pages)
  - `xdvdfs_reader`, `source_probe` (PS3 / wrong-disc detection), `extractor` (worker, journal)
  - `disc_manifest` (generated header)
  - `updater/` (check, verify, apply, rollback; `minisign.cpp` with Monocypher in
    `port/thirdparty/monocypher/`)
  - `paths` (AppData, portable)
- `main.cpp` switches from `REX_TITLE_APP` to `REX_TITLE_APP_MAIN`. That file is shared with the
  Quit Game worker. Per the roadmap rule, this waits until port/src is free.
- Repo additions: `release/release.ps1`, `release/setup.iss`, `tools/scripts/disc_manifest.py`,
  `docs/dumping.md`, `CHANGELOG.md`, `LICENSE`, `THIRD_PARTY_NOTICES.txt`.

## 9. Implementation order
1. **Spikes (about a day):**
   - (a) ImGui pages before `LaunchTitle`. The present loop runs without guest frames, but
     `WaitForFrame` has a 100 ms timeout. Check that the UI isn't stuck at about 10 fps and that
     D3D12 `BeginPresent` succeeds with no title. A small SDK change might be needed.
   - (b) Boot from the 7.8 GB ISO via `game_root` on Windows (section 4).
   - (c) Override `app.root` in `OnConfigure`.
2. **Paths and `install.toml`, `CheckInstall`, the manifest tool and generated table**, and
   `--verify`.
3. **XDVDFS reader, probe and extractor** with resume. Test it against Dan's ISO on this box
   first. All of this is plain C++ with no window, so it can be unit-tested on Linux.
4. **Wizard UI**, then a play-test on Windows once Dan is free.
5. **Updater:** check, verify, apply, rollback. **It must be in the first public release.**
   Players who install a version without it can never auto-update, so the first release must
   include at least check-and-notify, and preferably the whole thing.
6. **Setup.iss, release.ps1 with audits, CHANGELOG, LICENSE.** Then a dry-run release to a
   **draft** on a private test repo or a draft release, published only on Dan's go.
7. Later: the mods/fixes overlay mechanism, no-copy mode polish, signing if chosen.

Shader pre-compilation (section 10) slots in as follows:
- Its SDK spike (10.5, step 1) runs with the spikes in step 1.
- The recipe tool and cache rebuild (10.5, steps 2-3) come after step 3 (they need the installed
  files).
- The progress screen (10.5, step 4) comes with step 4.
- Shipping the list (10.5, step 5) comes with step 6. It must be in the **first public release**,
  because the first release is the moment players first see pop-in.

## 10. Shader and pipeline pre-compilation (no pop-in on first play)

### 10.1 The problem, measured
- Dan sees textures and objects appear late on a fresh install. The cause is pipeline creation.
- ReXGlue's D3D12 backend runs with `gpu.xenos.async_shader_compilation=true` (the default).
  When a draw needs a pipeline that isn't ready yet, `D3D12CommandProcessor` **skips the draw**
  (`command_processor.cpp:2275`, where a `GetD3D12PipelineByHandle` null result means return
  true). The object is invisible until a background thread has created the pipeline. That is the
  pop-in.
- **The SDK keeps two files** in `<cache_root>\shaders\shareable\`:
  - **`445007EB.xsh`** holds the **guest shader microcode** verbatim, magic `XESH`, as a header
    plus Xenos ucode dwords for every shader seen. **These are game bytes.**
  - **`445007EB.<rov|rtv>.d3d12.xpso`**: magic `XEPS`/`DXRO|DXRT`, a version, then
    `PipelineStoredDescription` records. Each record is an XXH3 description hash plus a
    `PipelineDescription`: VS/PS ucode hashes, shader modification keys, depth, stencil, blend
    and cull state, and RT formats (`d3d12/pipeline_cache.h:199-248`).
  - **The xpso holds no game bytes.** It is hashes and render state, the same category as the disc
    manifest hashes in section 3.3.
  - Vulkan keeps its own `.<fbo|fsi>.vk.xpso` next to it.
- **At startup** (`PipelineCache::InitializeShaderStorage`, called when the title attaches) the
  SDK:
  - reads the xpso
  - reads the xsh and translates the needed shaders
  - creates **every** stored pipeline on up to N−1 threads, on the command-processor thread, before
    any guest draw
- That is why Dan's second run has no pop-in.

**Timings from Dan's logs (RTX 4070 SUPER, `notes/logs/`):**

| Run | Pipelines | Created in | What it means |
|-|-|-|-|
| `aniso16-rov` | 744 | **0.51 s** | Warm: the NVIDIA driver's own shader cache already had them |
| `win-eatlead_003` (rtv path) | 2961 | 0.32 s | Warm, rtv path |
| `scale2-rov` (resolution scale 2) | 836 | **56.0 s** | Cold: the scale changes the DXBC, so the driver recompiled everything. **The game sat at 1 fps for 56 s with no feedback** |

Translating ucode to DXBC is cheap (576 shaders in 2-25 ms). **The cost is the driver compiling
DXBC to GPU code.** That depends on the player's GPU and driver, so it can never be shipped.
It can only be done ahead of play. Three things make the driver compile cold again:
- a first install
- a GPU or driver change
- any setting that changes the translated shaders: resolution scale, `rov`/`rtv`, MSAA, an SDK
  update that bumps the DXBC translator

### 10.2 What we ship, and what counts as game-derived
| Item | Content | Ship it? |
|-|-|-|
| `.xpso` pipeline list | render state plus ucode hashes | **Yes.** No game bytes, like the disc manifest |
| `.xsh` shader microcode | verbatim Xenos ucode copied from the disc | **No.** These are game bytes. Rebuild it on the player's PC |
| Translated DXBC | a translation of game shaders, like the exe is a translation of code | Not needed. The SDK doesn't load DXBC from disk, and translating is ~20 ms anyway |
| Driver PSO blobs | GPU and driver specific | Can't. They only work on the machine that made them |

**Rebuilding the `.xsh` from the player's own files, checked this session:**
- I took the 39 shaders in this box's Linux run cache (`port/run/cache/.../445007EB.xsh`) and
  searched the extracted disc for them (script in this session's scratchpad, not kept).
- **Every pixel shader occurs byte-for-byte** in the game files:
  - in `RenderConfig/0000000100000001.rcfg` (the shared render config)
  - in the map file (`Maps/CE314EA5F3F1F99E.map`)
  - and two in the XEX image
- **No vertex shader matches exactly, but each lines up with the file bytes apart from one
  contiguous run of dwords.**
  - For example, 17 of 93 dwords differ, at dword indices 13-29. That is the vertex-fetch
    instruction block.
  - This is consistent with Xbox 360 D3D patching each vertex shader's fetch instructions (stream,
    offset, stride, format) when it is bound with a vertex declaration.
  - A few VS fuzzy matches were noisy (anchor hits in the wrong place). The real tool must check
    the final hash, not trust the anchor.
- **So the recipe per shader is:**
  - the XXH3-64 ucode hash
  - the type and dword count
  - the source: a disc-manifest file ID plus byte offset, or the decompressed XEX image via the
    SDK's public `rex/filesystem/xex.h`
  - for vertex shaders, a list of `(dword index, XOR delta)` pairs
- **The XOR deltas reveal nothing without the player's own file.** Shipping them is no more
  game-derived than the hashes. This is open decision 9.
- The installer rebuilds each shader, **checks its XXH3-64 against the recipe**, and writes the
  `.xsh`. Any shader that fails is dropped. Its pipelines then fall back to lazy creation (10.4),
  which is never worse than today.
- Size estimate: about 1-3k pipelines × ~90 bytes ≈ 100-270 KB of xpso per render path. A few
  hundred recipes ≈ 10-30 KB. Both ship as updater-owned files in `<program>\data\shaders\`.

**Collecting the list**
- **Coverage:** a release's list is the **union** of the xpso files from every play-test session,
  per render path (`rov`, `rtv`, Vulkan `fbo`/`fsi`). Dan's sessions only reach part of the game,
  so coverage grows with play-testing.
  - **Playthrough checklist before 1.0:** every level, every cutscene, every weapon and effect,
    and the menus.
- **Tool `tools/scripts/pipeline_list.py`:**
  - merges xpso files and removes duplicates by description
  - drops records whose description hash doesn't verify
  - builds recipes for any new shader hashes from the local play-test `.xsh` plus the extracted
    disc (both local only)
  - **drops pipelines whose shaders have no recipe**
  - prints coverage: pipelines and shaders per path, plus what is new since the last release
- **Player contributions:** an opt-in **"Export pipeline list"** button in the settings overlay
  writes the player's xpso. It holds no game bytes, so it is safe to attach to a GitHub issue.
  - There is no automatic upload.
  - Submitted files go through the same tool: hash-verified, and limited to shaders we have
    recipes for, so junk or hostile input can't get into a release.
- **Versioning:** the xpso header version is
  `max(PipelineDescription::kVersion, DXBCShaderTranslator::Modification::kVersion)`. A mismatch
  makes the SDK **discard the file**, including the player's own discovered pipelines.
  - The release script must assert that the shipped lists' version equals the built SDK's. The
    exe can print it with `--print-shader-storage-version`.
  - An SDK upgrade means regenerating the lists. The descriptions themselves usually survive; the
    tool rewrites the header only when the description layout is unchanged.

### 10.3 "Optimising shaders": when and how
**Cache preparation** is pure file I/O, about 1-2 s. It runs at the end of the install wizard,
after every update, and from **Verify game files**:
1. Rebuild `445007EB.xsh` from the recipe and the installed files, hash-checked.
   - Keep any shaders already in the player's file. The SDK appends newly seen ucode there during
     play.
2. **Merge** the shipped xpso for the current render path into the player's own xpso: the union,
   deduplicated.
   - **Never discard pipelines the player discovered.** If the player's file has the wrong
     version, it is set aside as `.old` and replaced by the shipped list.
   - Writes are atomic (temp file plus rename).
3. Write `shaders.state` in the cache folder:
   - the shipped list hash and the storage version
   - render path, resolution scale and MSAA
   - adapter vendor, device ID and UMD driver version (DXGI)
   - the exe version

**The compile** has to happen in the GPU backend. The SDK creates pipelines only inside
`InitializeShaderStorage`, on the command-processor thread, when the title attaches.
- **At launch**, any mismatch in `shaders.state` (or a missing file) means "the driver cache is
  probably cold". In that case:
  - Show a full-window ImGui screen titled **"Optimising shaders for your graphics card"**.
  - Show a progress bar with pipelines done of the total, a time-remaining estimate, and the
    reason: "First launch", "Game updated", "Graphics driver changed" or "Graphics settings
    changed".
  - Keep the guest from running until it finishes, so there's no frozen-at-1-fps window, no audio
    over a black screen, and no pop-in afterwards.
- **Time-based safety net:** even when the state matches, the screen appears if pipeline creation
  is still running after 0.5 s. That covers driver caches cleared by Windows Disk Cleanup or a
  driver reinstall without a version change. On a warm cache (0.3-0.5 s measured) the player sees
  nothing.
- **Settings that change translation** (resolution scale, `render_target_path`, MSAA) are already
  `kRequiresRestart`. The settings overlay warns: "Changing this re-optimises shaders on the next
  start (about a minute)".
- **Where it runs: preferably as the wizard's final page.**
  - If spike 10.5(1) shows the D3D12 command processor and pipeline cache can be brought up and
    fed the storage before `LaunchTitle`, the install wizard ends with this page, as Dan asked.
  - If not, the same screen appears as the first thing after **Play**. To the player it looks
    like the wizard's last step either way.
- **Cancel or skip:** a **Skip (may cause brief missing objects)** button. Skipping lets the rest
  finish in the background with the existing async path. This matters on slow PCs, where the
  compile can take several minutes.

**SDK changes needed** (small; upstream them to ReXGlue, carry them as a patch until merged):
- Progress counters: total and created pipelines, plus the phase (translate or create), readable
  from `IGraphicsSystem`. All the counting already exists in `InitializeShaderStorage`.
- A way to wait for storage creation before the guest's first command buffer. The call is
  currently queued with `blocking=false` (`xenos_graphics_driver_base.cpp:194`), and the
  `blocking` path already exists, so this is mostly plumbing plus a setting.
- Optional, later: an `ID3D12PipelineLibrary` cache in `shaders/local/` (the SDK's own comment
  reserves that folder). Warm launches would then skip even the 0.5 s, and launches after a
  driver-cache wipe would be fast. That is a nice-to-have, not required.

### 10.4 Fallbacks for pipelines not in the list
After prebuilding, pop-in can only come from descriptions nobody has recorded yet: an unplayed
corner of the game, or an unusual setting combination. Options:
1. **Hold the loading screen until the level's pipelines are ready.**
   - The list gets per-map tags: the map file hash in which each pipeline first appeared, recorded
     by the collection tool from play-test logs.
   - A hook at map-load completion waits until that map's tagged pipelines are created, capped at
     about 15 s.
   - The hook point is the `LoadComplete` / loading-screen script path in qol-flow.md (c). It
     shares the hook with the Faster Loading QoL work, so the two must be designed together: one
     removes the `LoadingMapMinTime` 2 s floor, the other may extend a load.
   - **Honest limit:** with the full list built at startup, a level's *known* pipelines are
     already ready, so this hold only matters if startup creation becomes progressive (below).
     It can't help with pipelines nobody recorded, because a pipeline is only known once a draw
     asks for it.
2. **Progressive startup** (pairs with 1):
   - Create the front-end and menu set first, then let the player reach the menu.
   - Compile the rest in the background, ordered by the level the save file is on.
   - Hold the loading screen only if that level's set isn't done.
   - This brings a cold first launch down from about a minute to seconds, but needs the per-map
     tags and the SDK progress hooks.
3. **For genuinely unknown pipelines**, choose between pop-in and a hitch.
   - `gpu.xenos.async_shader_compilation=false` makes the draw wait for its pipeline: a hitch of
     tens of milliseconds the first time an effect appears, instead of an invisible object.
   - Recommendation: keep async on during gameplay (hitches are worse for a shooter), and rely on
     coverage.
   - New pipelines are counted and logged, so play-testers can export their list and close the
     gap. This is open decision 10.

### 10.5 Implementation steps
1. **SDK spike:**
   - Can storage creation run before `LaunchTitle`, and report progress?
   - Does blocking the guest until creation finishes keep the window responsive? Overlays draw
     from the present thread, which runs independently.
   - Measure a **cold** compile of the full rov list on Dan's PC: clear the NVIDIA DX cache, or
     change resolution scale and back. This needs Dan's go-ahead; it's his PC.
2. **`pipeline_list.py` and the recipe builder.** Validate them on this box:
   - Rebuild the Linux `.xsh` from the recipe and the disc, then compare.
   - Then collect Dan's Windows `rov` and `rtv` xpso and xsh from `D:\matt-hazard\run\cache\`
     **when he OKs touching the PC**. The xsh stays local and is never committed.
3. **Cache preparation** in the wizard, after updates and in verify, plus `shaders.state`.
4. **The "Optimising shaders" screen** with skip, the time-based safety net, and the settings
   warning.
5. **Release integration:**
   - lists and recipes go under `<program>\data\shaders\`
   - the version assertion
   - a coverage report in the release notes draft
   - **content audit:** the shipped shader files must not contain any ucode run longer than a few
     dwords from the disc. The audit checks this directly, by searching the shipped files for
     every recipe shader's bytes.
6. Later: per-map tags, progressive startup, loading-screen hold, PSO library.

## Open decisions for Dan
1. **Licence for the repo.** There is no `LICENSE` file yet. It's needed before the first release.
   It decides what others may reuse, and it is listed in the shipped notices. A permissive licence
   (MIT or BSD) matches ReXGlue.
2. **Code signing:** launch unsigned with click-through instructions (recommended), or pay for
   Azure Artifact Signing or Certum. Any certificate puts a real name on the binary.
3. **Data file hash mismatch:** a warning with "Install anyway" (recommended), or a hard block.
   An unknown `default.xex` is always blocked.
4. **No-copy ISO mode:** offer it as an advanced option (recommended, if spike 1b passes), make it
   the default, or leave it out.
5. **Where releases are built:** Dan's PC only (simple, but it competes with play-testing), or
   also a cross-build here with clang-cl + xwin. A cross-build is untested and needs its own spike.
6. **Update check default:** on (recommended, shown on the Done page with an untick box) or off.
7. **The release exe contains compiled code derived from the XEX.** This is the same model as
   Unleashed Recompiled, and Dan's decision 1 already accepts it. The rule "never publish
   generated code" will apply to the generated C++ source, the PDBs and the map files. The release
   audits enforce that no game data ships. Confirm this reading.
8. **Setup.exe and zip:** ship both (recommended), or Setup only. The zip costs nothing extra
   because it is also the update package.
9. **Shader shipping boundary:**
   - The pipeline description list (`.xpso`: hashes and render state) is treated like the disc
     hashes and shipped.
   - The shader microcode (`.xsh`) is game bytes and is never shipped. It is rebuilt from the
     player's disc.
   - The vertex-shader **XOR deltas** in the recipe are meaningless without the player's file.
   - Confirm all three. The alternative is no recipe at all, meaning a first-launch compile only
     for shaders the player has already seen, which doesn't fix first-play pop-in.
10. **Unknown pipelines during play:** keep async (brief invisible objects, recommended) or switch
    to sync (a brief hitch instead).
    - Also: should the "Optimising shaders" screen offer **Skip**? (Recommended: yes.)
    - And is progressive startup (a shorter first launch, at the cost of per-map tagging work)
      worth doing before 1.0?

## Decisions (Dan, 2026-12-07): all recommendations accepted
1 MIT licence. 2 ship unsigned, with SmartScreen instructions. 3 hash mismatch: warn plus "Install anyway"; an unknown default.xex is always blocked.
4 no-copy ISO mode as an advanced option only (if the spike passes). 5 releases built on Dan's PC via a one-command script.
6 update check on by default (an untick box on the Done page). 7 the reading is confirmed: never publish generated C++, PDBs or map files.
8 ship both Setup.exe and a zip. 9 ship the pipeline description list and hashes only; never ship microcode.
10 deferred until notes/shaders.md (ubershaders may supersede it).

## Implementation log

### Milestone 1: install wizard (2026-12-07, branch feature/installer)
- **Code:** `port/launcher/`.
  - `core/` is plain C++23 with no SDK dependency, unit-tested on Linux.
  - `ui/` is the ReXGlue layer: settings, the startup flow, and the ImGui wizard dialog.
  - `tools/disc_tool.cpp` builds `eatlead-disc-tool`: manifest, hash-report, probe, install,
    verify and check.
  - Vendored code is in `port/thirdparty/` (see its README).
- **Manifest:** `port/data/disc_445007EB.txt` holds 11,265 files and 5,877,963,527 bytes, with
  `$SystemUpdate/` skipped. It contains XXH3-128 hashes, sizes and names only.
  - It was generated twice, from Dan's ISO through our XDVDFS reader and from the extract-xiso
    folder. The two match on every file.
  - It is compiled into the exe through `cmake/embed_bytes.cmake`.
- **Format change from the design:** the manifest is a small line format, not TOML (11k entries).
  `install.toml` is TOML (toml++).
- **Startup:**
  - `main.cpp` now uses `REX_TITLE_APP_MAIN(EatleadApp, eatlead::launcher::Main)`, and
    `OnConfigure` calls `launcher::Configure`. Those are the only edits to existing files, plus
    `add_subdirectory(launcher)` in `port/CMakeLists.txt`.
  - **Dev mode:** any `--title.game_root` (command line, config file or environment) skips the
    launcher, so the existing Windows and Linux launch commands are unchanged.
  - **Portable mode:** `portable.txt` **or an existing `eatlead.toml` next to the exe** keeps
    everything in the exe folder, as before. Otherwise settings and saves move to
    `%APPDATA%\EatLeadRecomp` and the cache and logs to `%LOCALAPPDATA%\EatLeadRecomp`.
- **Settings** (all registered, so the PC Settings menu can list them):
  - `installer.run_wizard` and `installer.verify_on_next_start`: one-shot, restart-only, cleared
    once acted on.
  - `updater.check_on_startup`, `updater.channel` (stable or beta), `updater.check_interval_hours`,
    `updater.keep_previous_version`, `updater.rollback_on_next_start`.
  - `updater.skipped_version` and `updater.feed_url` are debug-only.
- **Measured on this box (page cache warm):**
  - Probing the ISO: 48 ms.
  - Copy plus hash from the ISO: about 470 MB/s. A full verify of the ISO in place: 12 s.
  - Resume after a hard kill re-copies at most the last 256 MB or 50 files (the journal sync
    interval).
- **Not done yet:** a "Verify game files" button on the title-data-error prompt. It needs
  `OnTitleExit` in main.cpp, which the Quit Game work owns; `installer.verify_on_next_start`
  covers it for now.
- **Verified on Linux:** the real exe under Xvfb with lavapipe Vulkan, driven by xdotool with
  screenshots, ran this sequence:
  - Welcome, type the ISO path, Options (7.0 GB needed), Install with progress.
  - Cancel with confirmation, Paused, Quit.
  - The next start opened on "Finish installing?", and Resume reached "Installed and verified"
    (11,265 files).
  - The update box was unticked (saved as `updater.check_on_startup = false`), then Play launched
    the title from the installed copy into its intro FMVs.
  - Config landed in `$XDG_CONFIG_HOME/EatLeadRecomp`, cache and logs in
    `$XDG_CACHE_HOME/EatLeadRecomp`.
- **Spike results:**
  - (a) ImGui pages draw before `LaunchTitle`. With no title running the present loop waits 100 ms
    for a guest frame (`present_thread.cpp` `kFrameWaitMs`), so the wizard repaints at **about
    8-10 fps**.
  - The SDK writes `io.MouseDown` directly instead of queueing button events. At that frame rate
    a normal click (press and release inside one frame) is lost.
  - **Workaround in the dialog, no SDK change:** the dialog listens to raw input and treats a
    left-button release that no frame saw held as a click on the hovered item. Enter's key-up
    submits a typed path the same way, and input trickling is off while the wizard shows.
  - **Upstream fixes worth sending to ReXGlue:** queue mouse buttons with
    `io.AddMouseButtonEvent`, and use a shorter present wait when no guest frames arrive.
  - (b) The title boots straight from the 7.8 GB ISO via `--title.game_root=<iso>` on Linux. It
    still needs testing on Windows D3D12.
  - (c) The `app.root` / `user_root` / `cache_root` / `log_root` override from `OnConfigure` works.
- **Mutation testing:** 13 load-bearing guards were broken one at a time, and each turned a test
  red:
  - executable hash, title ID and truncation checks
  - per-file hash compare, resume source stamp and resume size check
  - marker and image stamp in the startup check
  - "folder has other files" and "target inside source"
  - delete-only-our-files, manifest path checks, and the XDVDFS loop guard
- **Integration note for the Quit Game work:** `eatlead_quit.cpp` mounts
  `{cache_root}/eatlead_patch`. With the launcher, cache_root is
  `%LOCALAPPDATA%\EatLeadRecomp\cache` (unless portable), and nothing creates that folder on a
  player's machine yet. It probably needs generating at install time from the player's files, as
  the shader recipe does.

### Milestone 2 log: updater (2026-12-07)
- **End-to-end on Linux.** I built the real exe twice, as 0.0.1 and 0.0.2, from this branch, then
  ran it under Xvfb.
  - The local feed held a zip, `update.toml` (made by `eatlead-disc-tool make-update`) and a
    signature from the official minisign 2.0.0.
  - Run 1: no wizard (installed), the title started, and the background check found 0.0.2 and
    cached it.
  - Run 2: the offer showed the notes. Update now downloaded, verified and swapped, then
    restarted. The new copy logged `version 0.0.2, pending state 1` and launched the title.
  - The journal went `swapped` → `verifying` (boots 1) → `done` after 60 s of play. Staging was
    cleaned up and the backup kept.
  - `--updater.rollback_on_next_start=true` restored 0.0.1, exited cleanly and restarted as 0.0.1.
- **Bugs found and fixed on the way:**
  - A release ranked below its own betas (semver; a test caught it).
  - On Linux the restart launched `.update/backup/eatlead`, because `/proc/self/exe` follows the
    rename. The exe path is now captured before the swap.
  - Zip extraction dropped the execute bit (Linux).
  - The restart passed one-shot flags (`--updater.rollback_on_next_start`) to the new copy.
- **SDK bug (Vulkan only, upstream it):** `VulkanImmediateDrawer::OnLeavePresenter`
  (`src/gpu/xenos/host/vulkan/vulkan_immediate_drawer.cpp:475`) destroys and frees
  `texture_upload_buffers_submitted_` but doesn't clear the vector, and the destructor frees them
  again at shutdown.
  - ASan confirmed the double free. It shows as a crash report when the app exits soon after a UI
    texture upload: the old copy after an update, exit 134.
  - The D3D12 drawer clears its list, so the Windows default is not affected.
  - The fix is `texture_upload_buffers_submitted_.clear();` after the loop.
- **minisign 2.x makes post-quantum (SLH-DSA) keys by default.** The release key must be made with
  `minisign -G -E`; the release script checks the key type.
- **Beta channel:** instead of parsing the GitHub API, a fixed prerelease named `beta-channel`
  carries the current beta's `update.toml`, which the release script updates. Stable reads
  `releases/latest/download/`. A beta-channel client checks both and takes the newer.

### Review fixes (notes/review-skips-installer.md §2), and where the code now differs from the design above
- **I1 (security).**
  - Only files listed in the disc manifest are installed. Anything else in an image is counted and
    skipped.
  - Names from an image must pass `IsSafeName`, which refuses `C:x`, `..`, Windows-invalid
    characters, trailing dots and spaces, and device names such as `nul` or `COM1.txt`.
  - Every target path goes through `ContainedPath`, which must stay inside the install folder.
  - "Start over" deletes only manifest files (and their `.partial` copies) inside the folder. It
    no longer replays the journal's paths.
- **I2.**
  - Space needed counts only manifest files that are missing or the wrong size, plus the largest
    file (its `.partial` sits beside the old copy). So a repair over an existing install needs
    little more than one file.
  - The wizard targets the existing install for a repair, not a fresh default folder.
- **I3.**
  - Free space is injectable (`InstallPlan::free_space`, `WizardModel::SetFreeSpaceProvider`), so
    tests drive the refusal itself.
  - The space check now runs *before* the completion marker is removed, so a refused repair leaves
    the working install recognised.
- **I4:** the updater landed (`ad66d7a`, `a36fa8b`), so the `updater.*` settings and the update
  tick box now act.
- **I5.**
  - "Start over" takes a second, deliberate confirmation (`RequestStartOver` then `StartOver`).
  - A latched missed click only counts on an item the pointer rested on the previous frame. Latched
    input is dropped for two frames after a native file picker closes.
- **I6:** a cancelled *verify* offers "Carry on checking" or "Back to the game", and never touches
  `install.toml`.
- **I7:** install folders longer than 200 characters are refused on the Options page, with a
  suggestion (Windows MAX_PATH).
- **I8:** `report_.resumed` is now written under the lock.
- **I9:**
  - The startup check deliberately ignores the manifest ID in the marker. A new release that adds
    known dumps must not force a reinstall; the `default.xex` hash is what matters.
  - The resume journal is an append-only text log, `.eatlead-install.log` (`D path` / `M path`
    lines after a header). It is not a rewritten JSON file.
- **Tests:** each fix has a test in `tests/test_review.cpp`. Reverting each fix (14 mutations) turns
  its test red.

### Re-review fixes (R1-R4)
- **R1:** the target and space check (it looks at every game file already in the folder) runs on a
  background thread, and only again when the target, the choice or the disk changes (a finished
  job, "Check again"). There is no 2-second timer any more. The Options page shows "Checking the
  space on your drive..." until it has an answer.
- **R2:** opening an image refuses only names the reader can't handle (`..`, slashes, control
  characters). Windows-unsafe names such as `aux.dat` or `C:x` can't reject a good image: they are
  never in the manifest, so they are never installed.
- **R3:** a missed click counts on an ordinary item that is under the pointer now, so a quick
  move-and-click works again. Destructive buttons ("Yes, delete…") also need the pointer to have
  rested on them in the previous frame (`AcceptMissedClick`, unit tested).
- **R4:** when the copy is a repair of a finished install, "Start over" removes only the resume log
  and `.partial` files, and says so. The game files stay until they're replaced. The pending
  `install.toml` keeps the old file count, so a restart mid-repair still knows it is a repair.
- **R5 (info):** the `ContainedPath` component loop is defence in depth behind
  `IsSafeRelativePath`; only Windows-specific roots would reach it.
- Each fix has a test in `tests/test_review.cpp`; 7 mutations (each fix reverted) all turn a test
  red. 65 tests.
- **First Windows desktop run (portable build, under `pc.lock`):** D3D12 on the RTX 4070 SUPER.
  - The wizard opened and preflight found 0 issues (driver 591.86 read correctly, Windows 11
    26200).
  - Closing the window exited the game with code 0.
  - The installer engine copied all 11,265 files on Windows in 115 s (CLI, from the extracted
    folder).

### Re-review 2 fixes (Q1, Q3-Q6)

- **Q4, uninstall.** `setup.iss` no longer deletes any folder. On a "Yes" it runs
  `eatlead.exe --delete-game-files` before the program files go. That calls `DeleteInstalledGame`,
  which runs only for a wizard-made copy (`kind = copy`, with our marker or journal present) and
  deletes through `DeletePartialInstall`: manifest files, `.partial` files, the journal and marker,
  then folders left empty. A player's own folder or disc image is never touched, and neither is
  anything else in the install folder. The prompt names the folder and says what's kept.
  `[UninstallDelete]` also removes program DLLs an update added (Q7).
- **Q1, stale backup.** `ApplyStaged` refuses to start a swap while `.update/backup` still exists
  after the cleanup.
- **Q3, secrets.** `.gitignore` covers `release/out/`, `*.key`, `*.pdb`, `*.map` and `*.minisig`
  (except the test vectors). `release.ps1` refuses to run if any of them is tracked, or if git
  can't be asked.
- **Q5, publishing.** `-Publish` never rebuilds. It verifies the files in `out/<version>` and
  uploads exactly those:
  - checksums against the signed `SHA256SUMS`
  - both signatures
  - `update.toml` is for this version and lists the staged exe
  - the exe's built-in version
  
  Every build also checks the exe's version (`eatlead-disc-tool exe-version` reads an
  `EATLEAD_VERSION=` marker string).
- **Q6, zip names.** The zip is written with `System.IO.Compression` using `/` names, and
  `make-update` refuses a package whose entries don't match the manifest paths exactly.
- **Q2** is documented in PLAYTEST.md (run Setup again to repair). Swapping the exe last with
  `ReplaceFileW` is not done; the updater code stays as reviewed.

### Fresh-install test on Dan's PC (2026-12-07, 0.1.0-playtest.1, unsigned dry run)

- **Setup:**
  - It installed to `%LOCALAPPDATA%\Programs\EatLeadRecomp` in about 3 s, with the desktop
    shortcut ticked by default.
  - Finish started the wizard. There's no Welcome page (Inno 6's default), so the first page is the
    shortcut task.
- **Wizard, on D3D12 at 1.5x scale:**
  - Preflight found 0 issues.
  - **"Find my game file..." hung the wizard on Windows.** SDL's picker never appeared, and the
    wizard waited forever.
    - Running it on the UI thread didn't help.
    - Our own `IFileOpenDialog`, owned by the game window, hung inside `Show` in the same way.
    - With no owner window it works.
    
    Fixed: on Windows the launcher shows its own picker (`ShowWindowsPicker`), unowned, on an STA
    thread of its own, while the wizard keeps drawing. It logs "picker: showing / chosen /
    closed". Verified: click → dialog → path → Ready page with the real ISO.
  - The pasted-path fallback (More options) worked. The real ISO was accepted, and the copy of
    11,265 files plus verification took about 3 min.
- **Game:** the next start went straight to the title screen. Start (Enter with `hid.mnk_mode`)
  led into the game.
- **Uninstall, with decoy files placed in the game folder:**
  - `eatlead.exe --delete-game-files` removed the 11,266 installed files and the emptied folders,
    kept all 3 decoys, and removed `install.toml`.
  - The uninstaller then removed the program files, `.update`, both shortcuts and the uninstall
    key.
  - Left behind by design: settings, cache and logs, plus the player's own files.
- **Not verified this run:**
  - The new Q4 prompt wording, on screen.
  - The uninstaller's GUI prompts. After the hung picker process was killed, new message boxes in
    the desktop session stopped appearing: the uninstaller's first phase and Setup's "Exit Setup"
    both hung invisibly. The same uninstaller ran normally outside the desktop session (SSH), and
    its GUI had worked at 22:43 before the hang. The last uninstall was run with `/VERYSILENT`.
- **Automation notes:**
  - The file dialog's name box is AutomationId 1148, a combo box whose edit has no ValuePattern;
    paste and press Enter instead.
  - SDL ignores a synthetic click without any mouse movement, so move a pixel while the button is
    held.
  - SDL maps keys by scan code, so send `MapVirtualKey` scan codes.

### Re-review 3 fix (Q8)

- **While a native picker is open, the wizard is modal to it.** It's drawn disabled (latched clicks
  and Enter are blocked too), under a notice saying "A file window is open. Choose your file there,
  or close it." The notice has two buttons:
  - "Show it" brings the picker in front, which also covers Q8b.
  - "Close it" cancels the picker.
- **Stale results are dropped.** `WizardModel::BeginPick` records the page and a count of page
  changes. `ApplyPickedSource` and `ApplyPickedTarget` drop a result once either has moved, so a
  picker result can't land after Install, or after the player leaves a page and comes back.
  `SetTargetChoice` works only on the Options page.
- **Quit, Finished and closing the window are checked while a picker is open.** Each one closes the
  picker (`WM_CLOSE` to its window) and leaves without waiting for it.
- **Tests:** two new tests. All 5 mutations of the guards were killed.

### Re-review 3 follow-up (Q12)

- **The wait for a native picker always has a way out**, even when the picker never shows a window
  (the original bug's symptom). `core/pick_wait` holds the rules:
  - Quit stays live while picking: it's drawn outside the disabled pages.
  - "Close it" always ends the wait. When a picker window exists, it's also sent `WM_CLOSE`.
  - After 5 s with no picker window, the notice says "The file window didn't open" and offers the
    path box. A typed path ends the wait and goes through.
  - Once the wait has ended, whatever the picker thread returns later is dropped. The detached
    thread owns its shared state.
- **Test:** a simulated picker that never creates a window. The player can quit, abandon and paste
  a path, and the late result is dropped. All 5 mutations of the rules were killed.

### Updater tests on Windows (2026-12-08, branch fix/updater-windows-tests)
Two updater tests failed on Windows. Neither was an updater defect.
- **`updater_q1_no_swap_while_an_old_backup_remains`: exit `0xC0000409`.** The test blocked a stale backup with a read-only folder, which on
  Windows is only an attribute: `remove_all` deleted it anyway.
  - The updater then correctly cleared the backup and swapped.
  - The test's own restoring `fs::permissions(...)` (no `error_code`) threw on the vanished folder. Uncaught, that called `abort()`, which
    Windows reports as a fail-fast (`0xC0000409`).
  - Every later test was silently skipped.
  - The updater calls every `std::filesystem` function with an `error_code`, and no updater code was on that path.
- **`update_failure_mid_swap_puts_everything_back`:** the same read-only-folder trick didn't stop a move into the folder.
- **Fix, in the tests only:**
  - `test::PinnedFile` blocks a file the way each system really does. On Windows it holds a handle without `FILE_SHARE_DELETE`, which is what
    a virus scanner or another program does. On Linux it makes the folder read-only, proved by a probe file, so a root run can't pass vacuously.
  - Both tests check that the pin held. The mid-swap test now pins an existing `new/helper.dll` and checks that it comes back unchanged.
  - The harness catches an exception per test and reports it as that test's failure, so one test can no longer end the run without a
    summary.
- **That exposed a third Windows-only failure,** which had been hidden behind the abort: `review_r2_odd_extra_names_dont_reject_a_good_image`.
  - It asked `fs::exists(".../Maps/nul")`, and `nul` is a device name on Windows, so the call threw.
  - The test now lists the folder instead. The install itself was right: none of the unsafe names were written.
- **Results:**
  - Launcher tests: 79/79 on Linux, and 79/79 on Dan's PC over SSH (clang-cl, VS 18, no game run).
  - **Mutation check on both systems:** removing the "backup still there" refusal turns q1 red, and making the mid-swap abort skip the undo
    turns the mid-swap test red.

### Preparing shaders: the wizard side (2026-12-08, branch feature/precompile-wizard)
This builds the installer half of notes/precompile-interface.md (on `feature/precompile-interface`). Where this differs from that note, its
"Open questions" W1-W11 say why. The SDK and the in-game "Optimising shaders" overlay belong to the shaders worker and aren't touched here.

**What's in it:**
- **`core/shader_state.*`**: `shaders.state` (TOML, atomic) with the `[prepared]` and `[warm]` stamps, plus the rules the overlay needs:
  - `PreparedIsCurrent`
  - `ColdReasonFor` / `ColdReasonText`, the §6 table, where the first rule to match wins
  - `ShouldWriteWarm`, which writes only on `kDone`, and never when the SDK created nothing although the prepared cache had usable
    pipelines for that path (W7)
  - `SaveWarm`
- **`core/shader_cache.*`**:
  - the cache paths, from the SDK's own `cache_root`;
  - the known pipeline storage formats: D3D12 `DXRT`/`DXRO` at 72-byte records, Vulkan at 68. The header version is big-endian;
  - the `.xpso` merge: the union deduplicated, the player's records first. A player file in another format is set aside as `.old`, and a
    shipped list in the wrong version or with unverifiable records is refused;
  - the recipe reader (a proposed format, W1);
  - the `.xsh` rebuild: hash-checked, keeping the player's shaders, and setting an old version aside;
  - `ShippedListHash`;
  - `ShaderCacheLock`, an OS lock that the game holds for its whole run.
- **`core/shader_prep_job.*`**: `ShaderPrepJob`, shaped like `InstallJob`.
  - Its thread is detached and its destructor only cancels, so nothing ever waits on it.
  - Once cancelled it renames nothing more and writes no stamp.
  - `NeedsPreparation` compares the stamp with the running exe, the shipped lists, the storage version and the disc.
- **The `kPreparingShaders` page**, between Installing (or a verify, or "Install anyway") and Done.
  - The launcher hands the model a planner, which returns no plan when another copy holds the lock, and then the page is skipped.
  - The page shows a bar, Quit, and Skip after 10 s (`kShaderPrepSkipAfter`). Done shows its one-line summary.
- **The start:** after an update (a stale `[prepared]`), `PrepareShadersAtStart` runs the same job before `LaunchTitle`. Its dialog appears
  only after 1 s and offers Skip after 10 s. It doesn't run again right after the wizard's page, even if that page was skipped.
- **Uninstall:** `setup.iss` now always deletes `%LOCALAPPDATA%\EatLeadRecomp\cache`.
- **With no shipped lists** (every build so far), the page reads "Nothing to prepare." and moves on at once, and no `.xsh` is created.

**Tests:** `tests/test_shaders.cpp` has 30 cases (109 launcher tests in all), among them:
- each stamp input and each warm mismatch;
- the warm rule;
- the SDK header layout;
- a bad record cut off;
- union and dedupe;
- an old-format file set aside as `.old`;
- a wrong-version shipped list refused;
- cancel commits nothing;
- a `.tmp` left by a kill;
- the recipe round trip;
- hash-checked rebuilds (wrong offset, missing file, past the end, XEX, bad delta, unpatched VS);
- the lock;
- the job: stamps, nothing shipped, a damaged game, cancelled early and late, failure, and never waiting;
- the page: after install, verify and Install anyway; skipped without a plan; Skip after a stall.

**Mutation run:** 37 mutations of the guards (stamp inputs, cold reasons, the warm rule, merge refusals and set-aside, parse, rebuild
hash and deltas, cancel before every commit, the lock, the job's failures and destructor, the page and Skip), and all 37 are caught.

**Windows check (Dan's PC, over SSH, no game run):** the standalone launcher build at 780b9a4 compiles with clang-cl (VS 18).
- The 30 `shader_` tests pass, including `LockFileEx`.
- Two **updater** tests already on main fail on Windows, and this branch doesn't touch them:
  - `update_failure_mid_swap_puts_everything_back` uses POSIX permissions to block a folder, which Windows ignores.
  - `updater_q1_no_swap_while_an_old_backup_remains` aborts the test binary with exit `0xC0000409`, so the tests after it don't run.
- The UI layer (the page, the start-up dialog, the launcher wiring) was compiled against the SDK headers on Linux only.
  It hasn't been run in a window yet.

**Real-window check on Dan's PC (2026-12-08 03:36-03:51, under the PC lock).**

*Setup:*
- The game was built from `D:\matt-hazard\wt-installer` with this branch's `port/launcher` placed over it. The old launcher is kept as
  `port/launcher.installer-bak`.
- It ran from a portable folder, `D:\matt-hazard\tmp\pwrun`: an image install of the ISO, and a `data/shaders/recipes.bin` of synthetic
  recipes. These are random hashes at real offsets, so they hold no game bytes, never match, and make the job run for 14-41 s.

*What worked:*
- **Verify, then the page:** "Preparing the graphics" with a moving bar. **Skip** and its note appeared after 10 s. The page then went to
  Done by itself, with the summary line and Play. `[prepared]` was written.
- **Cache folder:** in portable mode the SDK's cache is `pwrun\user\cache`, so preparing from the SDK's own `cache_root` (W6) was needed.
- **Start-up path:** with `shaders.state` deleted (as after an update), the "Preparing the graphics" dialog showed at 1.4 s, with a bar, and
  Skip after 10 s. It finished and stamped, and then the game launched. Closing the window exited in 0.4 s.

*Not yet tested: clicking Skip, Quit and Play.*
- The PC was locked. The lock screen was in the foreground, so injected clicks went nowhere, while `PrintWindow` still captured the game
  behind it.
- The page logic itself is covered by the unit tests (`shader_page_offers_skip_so_a_stall_never_traps_the_player`). A real click needs Dan's
  session unlocked.

*Fixed after this check:*
- The start-up dialog gained Quit. The window fills the screen, so closing it isn't obvious.
- The Skip summary now reads "If anything still needs preparing, the game does it the next time it starts". The old wording claimed a
  next-start preparation, but after a verify of an already prepared cache there's nothing left to prepare.

*Mess cleaned up:* my first launch from the portable folder lacked the DLLs, and that left queued "eatlead.exe - System Error" boxes from
`csrss` behind the lock screen. I closed them by sending `WM_COMMAND` from an elevated task in Dan's session. My clicks can't reach those
boxes.

**Review fixes (notes/review-precompile.md, 2026-12-08).**
- **R1, the stamp contract with the runtime.** This now follows feature/precompile-runtime (a975549) and the interface note's "Changes from the
  runtime implementation" 1.
  - Preparation writes `<cache_root>/shaders/prepared.toml`: one `[prepared]` table with `version = 1`, `list_hash` (a string) and
    `pipelines_usable` (one integer). It never reads or writes `warm.toml`.
  - `shaders.state` and this side's `[warm]` model are gone (`WarmStamp`, `ColdReasonFor`, `ShouldWriteWarm`, `SaveWarm`). The runtime's
    `precompile_model.*` is the only copy.
  - **`pipelines_usable`** is the highest usable count among the lists of the backend in use. The SDK picks rtv or rov at launch, and both
    lists come from the same shaders. When it errs, it errs on the side of the runtime showing its screen.
  - The per-path counts are kept as `pipelines_usable_by_path`, for a runtime that knows its path.
  - `shader_prepared_is_what_the_runtime_reads` reads the file with a line-for-line copy of the runtime's `LoadPreparedSummary`. Replace it
    with the real function once both are on one branch.
- **R2, Skip racing the last rename.**
  - `CancelToken`: the cancel check, any set-aside, and the rename are one commit under a mutex, and `Cancel` takes the same mutex.
  - So when Skip returns, nothing more is renamed into place.
  - The temporary file is written before the lock, so Skip waits at most for a rename, never for a write.
- **R3, the backend.**
  - It is now `IGraphicsSystem::GetDriverName()` after `app.Init()` (the selected driver, with "any" resolved), not the platform. With no
    driver, or with `gpu.xenos.store_shaders=false`, there is nothing to prepare.
  - The backend is in the stamp, so switching drivers prepares again.
  - An `.xsh` of the other backend is set aside as `445007EB.xsh.<version>.old`, and the backend's own set-aside file is taken back. So
    switching drivers back and forth keeps the shaders each one met in play.
- **R1 of the installer re-review, the space check on the UI thread.**
  - The 2 s timer itself went in `e6a7656`. But pressing **Install** still recomputed the whole target check synchronously, about 11,000
    `file_size` calls on the UI thread.
  - `StartInstall` now only asks for fresh numbers. `Tick` starts the copy once the background check for that target is in, or drops the
    press when the check shows a problem.
  - Changing the target or the choice meanwhile cancels the press.
- **Tests:** 112 launcher tests in all. The new ones:
  - the runtime reading `prepared.toml`;
  - stale on each input, the backend included;
  - Skip mid-commit;
  - switching drivers back and forth;
  - Install never waiting on the UI thread;
  - a pending install dropped when the target or choice changes.
- **Mutation run:** 16 mutations of the new guards (the file and its keys, the version check, the backend as an input, taking an `.xsh` back
  and setting one aside per version, Cancel waiting for a commit, the re-check under the lock, the stamp written outside the token, Install
  on the UI thread, and a pending install surviving a target or choice change). All 16 are caught.
- **Windows:** the `shader_`, `review_r1` and `wizard_` tests pass on Dan's PC (standalone launcher build, over SSH, no game run).

### The wizard as an ordinary window, a 360 disc in the PC drive, honest progress, deleting the image (2026-12-10, branch fix/wizard-windowed)
Dan watched the published playtest's first run: the wizard filled the screen, so there was nowhere to drop the `.iso`.

**Why it filled the screen.** The wizard is not a window of its own. It is an ImGui dialog drawn in the game's SDL window, which the
SDK opens borderless fullscreen by default (`ui.fullscreen = true`). The same goes for the update prompt and the "Preparing the
graphics" dialog.

**Windowed launcher screens (`ui/launcher_window.*`, `core/window_layout.*`).**
- `LauncherWindow::Show` takes the window out of fullscreen through SDL (the launcher now links the same shared SDL3 the SDK's UI
  driver uses). It sizes it to 1000x720 logical px, the size the screens are laid out for. That is scaled by the display (window
  coordinates per logical pixel = display scale / pixel density), clamped to the work area including the frame, and centred.
  `LauncherWindowRect` is the pure part and is unit-tested.
- `Restore` runs once, just before `LaunchTitle`. It puts back the player's windowed rectangle (if they played windowed) and sets
  fullscreen exactly as `ui.fullscreen` says. Invariant: after Restore the window is fullscreen iff `ui.fullscreen`, and nothing the
  launcher changed is left in the player's settings.
- A first start (no `install.toml`) opens windowed straight away, with no fullscreen flash. `Configure` sets `ui.fullscreen=false` at
  the *title* layer, under the config file and command line. `Restore` resets it, the SDK's settings watch re-applies the real
  value, and a title-layer value is never saved.
- The settings layers were no use for the switch itself: a setting holds one value, so a runtime write would overwrite (and save
  over) the player's choice, and `kLock` can't be undone.
- Checked on Dan's PC:
  - the window is 1000x720 at 452,136 on 1920x1080, as the unit test predicts;
  - a real Explorer drag reaches the wizard (OLE drop, unchanged);
  - "Find my game file" opens and closes the picker;
  - Play hands over to 1920x1080 fullscreen;
  - nothing is written to `eatlead.toml`.
- Test-harness lesson: Dan's PC had an elevated console in the foreground, and Windows drops injected input from a normal-privilege
  process while an elevated window is in front. The desk script must run elevated (`/rl HIGHEST`) and hidden
  (`conhost --headless`), or its own terminal covers the game.

**An Xbox 360 disc in the PC's own drive (`core/optical_disc.*`).**
- A normal drive sees only the disc's ISO 9660 / DVD-Video placeholder ("play this on Xbox 360"), which ends before the game
  partition (0xFD90000 on XGD2). Known placeholder sizes are about 7-390 MB.
- Signature: an optical drive with media, a `VIDEO_TS` folder, a volume of at most 1 GB, and no `default.xex`. The volume label is
  not used: no source documents it.
- Scanned when the wizard opens for a first install, and again on `WM_DEVICECHANGE` volume arrival or removal (the game window is
  subclassed). Never polled; an empty drive is skipped without spinning up.
- Not verified against a real disc: Dan's PC has no optical drive. Synthetic layouts and the classifier are unit-tested and
  mutation-tested.
- A flashed drive that exposes the game's files (`default.xex` at the root) is not refused. It can be used through "My game is a
  folder of files"; nothing extra was built for it.

**Progress that never looks frozen, and honest time left (`core/progress_estimate.*`).**
- The bar counts each file as 256 KB of work on top of its bytes (`WorkFraction`). Through the ~9,000 small sound files, bytes alone
  barely move.
- The page shows MB done of the total, "Copying sounds (Italian): file N of 11,265", and a time left (`TimeLeft`):
  - nothing before 5 s;
  - the rate over the last 30 s;
  - the shown figure counts down and is replaced only when a new estimate differs by a fifth or 20 s;
  - a stall holds the figure;
  - clamped at 2 hours.
- No page promises a duration any more. "About a minute" for checking a folder took 5 min 16 s on Dan's PC (game on the 7200 rpm
  HDD).
- The resume journal is flushed every 2 s or 256 MB, instead of every 50 files. On 9,000 x 30 KB files on the server SSD the median
  went from about 2.9 s to about 2.5 s. A hard disk pays more per flush. What is verified is unchanged; a crash loses at most ~2 s of
  journal, and those files are copied again.

**Deleting the image after the install (`core/iso_cleanup.*`).**
- (a) Nothing reads the `.iso` after a verified copy. The game, shader preparation, re-checks and updates use the installed files.
  Resume uses it only for an unfinished copy. Only a reinstall or repair needs it, and the checkbox says so.
- (b) It is offered unticked, only for a fresh copy from an image where every file matched in this run. Never for a folder, an image
  the game plays from, a resumed copy, or accepted damage.
- (c) Ticked, Play saves the install, re-checks the file (size, last-write time, root directory hash, all taken at probe time), then
  moves it to the Recycle Bin.
  - **Windows silently deletes for good anything bigger than the volume's bin `MaxCapacity`.** A 4 TB sparse dummy proved it on Dan's
    PC, and a progress sink's `PreDeleteItem` did not catch it.
  - So the wizard reads `BitBucket\Volume\{GUID}` `MaxCapacity`/`NukeOnDelete` first. Too big, unreadable settings, or not a fixed
    drive all go to the wizard's own "Delete it for good?" question, with Keep as the big default button. The file is re-checked
    again before that delete. `FOF_WANTNUKEWARNING` stays as a last line.
- A failed delete only says so; the install stands.
- Limit: a different file with the same size, last-write time and root directory is not told apart (that would mean re-reading
  7 GB).

**Windows test run:** 178 launcher tests; the only failures are `minisign_matches_the_real_tool` and
`shader_audit_refuses_microcode_and_bad_lists`, which fail the same way on main (139 tests, 3 failing checks).

**Review round (independent reviewer, then a re-review of the fixes).** No path found that deletes without consent. Fixed:
- **The bin check used the drive letter's volume.** It now resolves the volume that really holds the file through its handle
  (`GetFinalPathNameByHandleW`, `VOLUME_NAME_GUID`), so a mounted folder, junction or symlink can't borrow C:'s bigger bin. An
  Explorer Recycle Bin policy (`NoRecycleFiles`, `RecycleBinSize`) means "ask".
- **The copy is checked as it's read, but wasn't flushed.** Every installed file is now flushed (`FlushInstalledFiles`) before the image
  is touched, and the image is kept if that fails. That case is worded as a drive problem, with the way to repair. It took 1.3 s for
  11,265 files on Dan's HDD.
- **A refused delete said the file was "still there" even when it wasn't.** Messages now tell "left alone", "still there" and
  "gone some other way" apart.
- **A disc change seen on another page was dropped.** It is now looked at once back on Welcome.
- **Time left was keyed by the job's address**, which a new job often reuses. It now uses a serial.
- From the screenshots:
  - sizes now use File Explorer's 1024-based units (the ISO Explorer lists as 7,651,848 KB showed as 7.8 GB, now 7.3 GB);
  - counts have commas;
  - the delete checkbox label ran off the page and now wraps underneath;
  - PC Settings' verify help no longer promises "about a minute", in all five languages.
- Checked on Dan's PC: `GetDriveTypeW` accepts the `\\?\Volume{GUID}\` path (the 1 MB dummy is recycled, and the 4 TB sparse dummy is
  refused and left in place). A cached ISO install took about 100 s; the bar kept moving through the sound files ("Copying sounds
  (Spanish): file 2,203 of 11,265", then 43% to 74%). A cold run like Dan's was not reproduced.

**Review of #32 (notes/review-installer-wizard.md), fixed:**
- **W1, a mounted .iso read as a 360 disc.** Double-clicking the .iso mounts it as a DVD drive with exactly the disc's video
  partition. The scan now asks each optical drive's driver (`IOCTL_STORAGE_QUERY_PROPERTY`) and treats `BusTypeFileBackedVirtual`
  as a mounted image. The headline becomes "Your game file is open as drive E:. That's fine." The backing file comes from
  `GetStorageDependencyInformation`, and the wizard offers it with its own "Use this file" button.
  - Found out on Dan's PC: the lookup only returns an entry with `GET_STORAGE_DEPENDENCY_FLAG_HOST_VOLUMES`, and the volume name
    has no closing backslash, which `GetVolumePathNamesForVolumeNameW` needs.
  - Dan's .iso mounted read-only (E:, `XGD2DVD_NTSC`, 5,576,704 bytes): classified as mounted and the backing file found, both
    elevated and as a normal user. The image still opens for install while mounted. After unmounting, its write time was unchanged.
- **W2:** the disc headline says "If the disc in drive E: is your Xbox 360 game disc..." unless the label starts with `XGD`.
- **W3:** new tests for a stray `AnswerPermanentDelete(true)` (before Play, after recycling, after a failure), a truncated image
  with its time put back, and identities with nothing recorded. `WhyNotSameIso` already compared size twice (the file, then the
  opened image). Removing only one was equivalent; removing both is now caught.
- **W6:** the delete isn't offered off Windows (only Windows' Recycle Bin is wired up). `FlushInstalledFiles` also fsyncs each
  folder off Windows.
- **Mutations** (all restored): mounted counted as a disc, the finder skipping mounted images, the mounted headline, the label
  ignored, any label counted, mounted winning over `default.xex`, D13 and I1 (both size checks) are all caught. I4 (the
  "nothing recorded" line) survives as equivalent: an empty path fails the "is it there" check, and an empty hash fails the hash
  compare.
