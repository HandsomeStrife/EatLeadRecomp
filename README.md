# Eat Lead: The Return of Matt Hazard: PC port

An unofficial, fan-made **native Windows version** of the 2009 Xbox 360 game *Eat Lead: The Return of Matt Hazard*.
It is not an emulator. The original game's code has been converted to run directly on a PC, which makes it fast and lets us
add things the original never had: 60fps, sharper graphics, keyboard and mouse, and quality-of-life fixes.

> **You need your own copy of the game.** This project contains **no game files**. When you install it, you point it at a disc image (ISO) made from
> **your own** Xbox 360 disc, and it copies the game from there. We can't provide the game, and we won't link to downloads of it.

---

## How to play (plain English)

**Playtesting? Follow the step-by-step guide with pictures: [PLAYTEST.md](PLAYTEST.md).**

**Need help? The [wiki](https://github.com/HandsomeStrife/EatLeadRecomp/wiki) has step-by-step pages for installing, controls, PC Settings,
saves, updates and fixing problems.**

> **Status: third playtest release out.** Download [v0.1.0-playtest.3](https://github.com/HandsomeStrife/EatLeadRecomp/releases/tag/v0.1.0-playtest.3) (a test build: expect rough edges, and please report problems).

**What you need**
- A Windows 10 or 11 PC (64-bit) with a reasonably modern graphics card (anything from the last ~8 years should be fine).
- About **7 GB** of free disk space.
- A disc image (`.iso` file) of **your own** *Eat Lead* Xbox 360 disc, USA/Europe version.
  - An ordinary PC DVD drive **can't read Xbox 360 discs**, so you need an image someone has made from your disc, for example with a modified console
    or a specially flashed drive. The PS3 version won't work.

**Installing**
1. Go to the **[Releases](https://github.com/HandsomeStrife/EatLeadRecomp/releases)** page and download `EatLeadSetup.exe`.
2. Double-click it. Windows may show a blue box saying *"Windows protected your PC"*. That's normal for small fan projects that haven't paid for a
   signing certificate. Click **More info**, then **Run anyway**.
3. Click **Next** until it finishes. It puts an *Eat Lead* shortcut on your desktop.
4. The first time it starts, it asks for your game in a normal window. It looks in your Downloads, Desktop and Documents folders by itself. If it
   doesn't find the file, click **Find my game file...** and choose your `.iso`, or drag the `.iso` from File Explorer onto the window.
5. It checks that it's the right game and copies it across. It shows roughly how long is left (longer from a hard disk), and you can pause and carry on later.
6. It prepares the graphics once (so the game doesn't stutter later), then you're straight into the game.

**Updating**
- When a new version is out, the game offers to update itself when you start it. Click **Update**. Your saves and settings are kept.
- If you start the game from Recomp Launcher, the launcher keeps it up to date instead, and the game doesn't offer its own updates.

**Report a problem**
- In the game: pause, then open **Options** (it opens PC Settings), the **Updates** page, and choose **Report a problem**. The game stays paused while it's open.
- Pick what kind of problem it was. If you have a keyboard, type what happened in the box. It's optional, and with a controller you can leave it empty.
  Then choose **Save report**.
- It saves `EatLead-problem-report-<date>-<time>.zip` on your Desktop. If the Desktop can't be used, it goes in a `reports` folder next to the game's
  logs, and the game tells you where. **Open folder** shows you the file.
- The zip has what you typed, a description of your PC, your PC Settings, where your game files are and the three newest logs, including the one from
  this session. Your Windows user name and your PC's name are removed from everything except what you typed. Other folder names, like where your game
  file is, are left in. It doesn't send anything by itself.
- If the game won't start, the same **Report a problem** link is at the bottom of the setup window (the screens that set up the game).
- Send that zip to whoever invited you to the playtest, or attach it to a
  [GitHub issue](https://github.com/HandsomeStrife/EatLeadRecomp/issues). More in the wiki: [Reporting a problem](https://github.com/HandsomeStrife/EatLeadRecomp/wiki/Reporting-a-problem).

**Controls**
- An Xbox controller works straight away.
- **Keyboard and mouse:** WASD to move, mouse to aim, left click to fire, right click to zoom, Shift to sprint, Space for cover,
  F to pick up guns or interact, R to reload, Esc to pause. You can change every key, and the on-screen button prompts switch to match whatever you're using.

**Keys and tools**
- You don't need these to play. They help when you report a problem.
- **F3** shows the frame rate. **F4** opens the engine's full settings list (use **PC Settings**, which **Options** opens, instead, unless we ask).
  **F7** lists achievements. **`` ` ``** (the key under Esc) opens a console with the game's log.
- Off unless switched on (we'll tell you how if we need them): **F10** marks the log when aiming goes wrong (`eatlead_kbm.debug_log`),
  and **F8** / **F9** nudge the camera (`eatlead_kbm.debug_keys`).
- Details: [Keys and tools](https://github.com/HandsomeStrife/EatLeadRecomp/wiki/Keys-and-tools) in the wiki.

---

## What we're improving, and where it's up to

| Improvement | What it means for you | Status |
|-|-|-|
| **Runs natively on Windows** | No emulator. The game's own code runs directly on your PC | ✅ Done |
| **60 frames per second** | Twice as smooth as the original 30fps, using the engine's own built-in 60fps mode. Button-prompt fights and slow motion should no longer run out in half the time (not yet timed in a real boss fight; the very slowest slow motion still runs fast) | ✅ Done (being play-tested) |
| **Flickering labels fixed** | Labels and decals on objects no longer flicker in and out | ✅ Fixed (our fix to the graphics engine) |
| **Fast startup** | No long black screen while graphics are prepared (56 seconds down to about 1) | ✅ Done |
| **Sharper image** | The game renders at double resolution and scales down to your screen, smoothing jagged edges | ✅ Done (2x is the default) |
| **Sharper textures** | Floors and walls stay crisp into the distance (16x anisotropic filtering) | ✅ Done |
| **Keyboard and mouse** | Proper mouse aim (1:1, no stick feel), every action on a key, rebindable | ✅ Done |
| **Keyboard button prompts** | On-screen prompts show your keyboard keys instead of Xbox buttons | ✅ Done |
| **Skip the intro logos** | Starts straight at the main menu | ✅ Done |
| **Skip any cutscene** | Every cutscene can be skipped (START, then Y), and one skip skips the cutscenes that follow it. Optionally skip them all automatically. Button-prompt fights are never skipped | ✅ Done (chains and auto-skip new in the third playtest) |
| **Quit button** | A *Quit Game* option in the main menu and *Quit to Desktop* in the pause menu (the original had none) | ✅ Done |
| **PC Settings menu** | Change every option here from inside the game, with no files to edit. One menu: the game's own options (volumes, brightness, aim speed, invert) are in it too, the same for every save slot. A page showing the controller's buttons comes later, as our own page | ✅ Done (**Options** opens it; the game's original Options screen is a setting away) |
| **Easy installer and updater** | Setup.exe plus a guided "point it at your ISO" install, and automatic updates. Recomp Launcher takes over the updates when it starts the game | ✅ Done |
| **Report a problem** | Saves a report zip to send us, from inside the game (Options, Updates page) or from the setup window | ✅ Done |
| **Faster loading** | Removes artificial waits the original added to loading and saving | ✅ Done |
| **Pause when you alt-tab** | The game pauses and goes quiet when you switch to another window | ✅ Done |
| **Resume where you left off** | Optionally start straight back at your last checkpoint | ✅ Done (switch it on in PC Settings) |
| **Save slots** | Keep several playthroughs side by side, so you can start a new game without losing your current one. A copy of your last good save is kept if a save looks damaged | ✅ Done (**Switch save** on the Game page of PC Settings; see PLAYTEST.md) |
| **Display type** | A *PC monitor* setting, for when dark areas look too dark on a monitor | ✅ Done (in PC Settings, Display) |
| **Pointer hides on the pad** | The mouse pointer goes when you use the controller or keyboard, and comes back when you move the mouse | ✅ Done |
| **Your disc's icon** | The shortcuts and the game window use the icon from your own game disc | ✅ Done (can be turned off in PC Settings, Display) |
| **No stutter on first play** | Graphics are prepared during install, so nothing pops in later | ✅ Done (the shader lists ship with the release) |
| **Upscaling and sharpening (FSR1 / CAS)** | Extra sharpness options, and better performance on slower PCs | ✅ Done (in PC Settings) |
| **Better shadows** | Softer, cleaner shadows, fixing some hard shadow lines on objects | 📋 Planned |
| **Ambient occlusion** | Subtle contact shadows in corners and under objects, which the original didn't have | 📋 Planned |
| **Better bloom and lighting** | Modernised glow and colour handling | 📋 Planned |
| **HD texture packs** | Support for higher-resolution replacement textures, loaded from a mods folder | 📋 Planned |
| **Field of view slider** | See more of the scene | ✅ Done (slider in PC Settings) |
| **4K and beyond** | Higher internal resolutions, for 4K screens | 📋 Planned |
| **Quick save anywhere** | Save outside the game's checkpoints | ⏸️ On hold. A true "save anywhere" isn't possible in this port (see notes/savestate.md); we may come back to it |

✅ done · 🔨 in progress · 📋 planned · 🤔 being investigated · ⏸️ on hold. Progress on each item is tracked in the [pull requests](https://github.com/HandsomeStrife/EatLeadRecomp/pulls).

### Known issues
- Some objects show a hard shadow line across them (for example, tub lids). This is in the original renderer too, not something we introduced. The *Better shadows* work will address it.

---

## For developers

<details>
<summary>Building from source</summary>

This is built with the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), which statically recompiles the Xbox 360 code to C++. We carry
a few fixes to it in our fork, [HandsomeStrife/rexglue-sdk](https://github.com/HandsomeStrife/rexglue-sdk).

**The recompiled C++ is generated locally from your own `default.xex` and must never be committed or shared.**

1. **Get the SDK submodule:** clone with `git clone --recurse-submodules`, or run `git submodule update --init --recursive` in an
   existing clone. `third_party/rexglue-sdk` is our fork pinned to its `eatlead/main` branch (v0.13.1 plus our patches, for example the
   decal depth-bias fix in notes/depthbias.md). The submodule URL is https, so cloning needs no GitHub account.
   Maintainers who push over SSH can keep https URLs everywhere with
   `git config --global url."git@github.com:".pushInsteadOf https://github.com/`.
2. **Extract your disc** to `game/disc/`, so that `game/disc/default.xex` exists. For example: `extract-xiso -x <your.iso> -d game/disc`.
3. **Build and install the pinned SDK** to `third_party/rexglue-sdk/out/install/<preset>`:
   - Windows: `powershell -ExecutionPolicy Bypass -File scripts\build-sdk.ps1`. Needs Visual Studio 2026 (Build Tools are enough) with the
     C++ workload and the Clang components.
   - Linux: `scripts/build-sdk.sh`. Needs clang-20, lld-20, libstdc++-13 and CMake 3.25 or newer (set `REXGLUE_GCC_INSTALL_DIR` if clang
     needs pointing at libstdc++-13).
   - The SDK's install registers itself in the CMake user package registry; the scripts remove that entry again.
   - Rerun this step whenever the submodule pin moves. Whoever moves the pin also sets `EATLEAD_SDK_BASE_VERSION` and
     `EATLEAD_SDK_MIN_PATCHES` in `port/cmake/EatleadSdkVersion.cmake` from `git describe --tags` of the new pin
     (`v0.13.1-15-gaf22f27` is base 0.13.1 with 15 commits of ours).
4. **Build:**
   ```
   cd port
   cmake --preset win-amd64        # or linux-amd64
   cmake --build --preset win-amd64-release
   ```
   - The build runs `rexglue codegen` against your XEX first.
   - The port finds the SDK only at `third_party/rexglue-sdk/out/install/<preset>`, never through the CMake user package registry,
     so another SDK on the machine can't be picked up by accident.
   - To use a different SDK build, pass `-DEATLEAD_REXGLUE_PREFIX=<installed prefix>`. `-DREXSDK_DIR=<sdk source>` builds the SDK
     in-tree instead.
   - **A build folder from before the submodule** remembers the plain v0.13.1 SDK. CMake now refuses it with an explanation,
     because that SDK would build an RTV port without the label-flicker fix. Run `cmake -U rexglue_DIR <your usual arguments>`
     once, or delete `CMakeCache.txt`.
   - An SDK without our patches is refused too. Ours reports the release it's based on plus our patch count (0.13.1.15 for the
     pinned SDK), and the port needs that base with at least the patches it pins (`port/cmake/EatleadSdkVersion.cmake`). So a plain
     release (0.13.1, or a later 0.14.0) fails with an explanation. Pass `-DEATLEAD_ALLOW_UNPATCHED_SDK=ON` to use one anyway.
   - At startup the game checks that every built-in default below names a setting the SDK has. It logs an error (and a debug build
     refuses to start) when one doesn't.

| Path | What |
|-|-|
| `port/` | The ReXGlue project: manifest, CMake build, and our hooks and settings in `port/src/` |
| `third_party/rexglue-sdk/` | Submodule: our ReXGlue SDK fork, pinned to `eatlead/main` |
| `scripts/` | `build-sdk.sh` / `build-sdk.ps1`: build and install the pinned SDK |
| `notes/` | Reverse-engineering notes and design documents, one per feature area |
| `game/disc/` | *(not in git)* Your extracted disc |

Settings can also be set on the command line (`--name=value`) or in `eatlead.toml` next to the exe.
They're all moving into the in-game PC Settings menu.
- **Precedence:** command line, then environment, then the file, then the port's built-in defaults.
- The graphics defaults below are built into the port (`port/src/main.cpp`), chosen by the A/B test in notes/depthbias.md. A saved config only
  stores values that differ from them.
- **Known limit:** "reset to default" in the SDK's settings overlay goes to the SDK's own default (for example 1x and 8x anisotropic) for the rest
  of the session, and the next start applies the built-in values again. The port can't change a setting's default yet. The PC Settings menu
  will reset to the built-in values itself.

| Setting | Default | Meaning |
|-|-|-|
| `eatlead.fps` | `60` | `60` or `30` |
| `eatlead.log_frame_stats` | `false` | Log ticks/frame, present interval and fps about once a second |
| `gpu.d3d12.render_target_path` | `rtv` (built in) | `rtv`: host render targets, fast. `rov`: exact EDRAM emulation in shaders, slower, with ~1.9 s per pipeline cold compiles |
| `gpu.xenos.depth_bias_shader_offset` | `true` | Decal polygon offset in the pixel shader on `rtv`; fixes the label flicker |
| `gpu.resolution_scale_x` / `_y` | `2` (built in) | Internal resolution scale: 2 = 2560x1440 from the 720p guest, 3 = 4K |
| `gpu.anisotropic_override` | `5` (built in) | 16x anisotropic filtering |
| `gpu.xenos.texture_cache_memory_limit_render_to_texture` | `128` (built in) | MB for the resolution-scaled render-to-texture resolves |
</details>

## Legal
This is a non-commercial fan project for preservation and personal use. It is not affiliated with or endorsed by Vicious Cycle, D3Publisher or Microsoft.
All trademarks belong to their owners. No game code or assets are distributed in this repository.
