# One settings menu: the game's Options inside PC Settings (investigation, 2026-12-11)

Investigation only. No product code changed. Investigated on origin/main c4c33d7.
Dan's PC was not used.

**Evidence:**
- Static reading of the disc data (`Games/0000000100000001.gam`, the front end map, the five `.loc` files) and of `recomp/image.bin` (capstone).
- Three headless runs of a scratch build with a temporary, log-only probe:
  - It hooked `gcValGameSetting` get/set, the gamma setter and `gcDoAudioBusOp`.
  - Its frame callback dumped the profile's option values and could write one of them.
  - It was removed afterwards.
- Guest addresses are virtual. "Verified" means it was seen in a run. "Static" means it was read in code or data only.

## TL;DR
- **The game's Options has 7 settings:** Invert Aim Pitch, Aim Speed, four volumes (Effects, Music, Voice, Interface), and Gamma (brightness). It also has one link, Controller Layout, which shows a picture of the 360 pad.
  - It has **no** difficulty, vibration, subtitles or sensitivity-curve options.
  - Difficulty is chosen at New Game only.
  - None of the 7 is already in PC Settings.
  - Two are close relatives of PC Settings rows: Invert (the mouse has its own) and Aim Speed (the controller's; the mouse has its own sensitivity).
- **Where they live:** 7 of the 10 floats in the `GS_Profile_Options` group of the in-memory profile, saved in `Profile1`.
  - `Profile1` is **bit-packed**, not raw floats. Our code must never edit that file.
- **Our code can read and write the in-memory values safely, mid-level too (verified):**
  - A host write of Aim Speed on the game thread, in a level, was the value the game's own Options screen showed.
  - It was also the value the game then saved, and the value it loaded on the next boot.
- **When they take effect:**
  - Camera settings: at once, because the camera script reads them every frame.
  - Gamma: the next frame, through two stores (to a float, then to a dirty flag).
  - Volumes: only when the game runs its `AudioSetupFromProfile` script. That happens when Options is accepted, at boot, and after cinematics. **Setting volumes live from our code is the one unproven part.**
- **Routing:** both retail Options rows (main menu, pause menu) run one `ShowDialog(DG_Options)` op each.
  - A `dialog_ops` listener can consume that op and open PC Settings. That is exactly how the PC Settings row works today (suites O and P).
  - **No data patch is needed**, so this is not the kind of change behind the pause menu memory corruption.
  - Back / Esc / B close PC Settings and return to the menu with Options focused, as they do now.
- **Recommended:**
  - Make our config the source of truth: a read-side override at the profile's single read function `0x821A3250`, so no profile writes and no profile saves.
  - Apply gamma directly. Prototype the live volume apply first.
  - Keep a switch back to the retail Options.
  - Effort: **about 5-7 days** with tests and review. Risk: low for routing, camera and gamma; **medium for volumes**.

## 1. What the game's Options offers

`DG_Options` (one dialog in the `.gam`, used by both the main menu and the pause menu). Its rows, top to bottom, with the
English labels from `DG_Options` in the `.loc` files (all five languages exist):

| Row (widget) | Label | Kind | Stored in `GS_Profile_Options` | Range / steps (verified) | Already in PC Settings? |
|-|-|-|-|-|-|
| `CameraInvert` | Invert Aim Pitch (Normal / Inverted) | checkbox (A toggles) | [0] `CameraInvertPitch` | 1.0 normal, -1.0 inverted | No. `eatlead_kbm.invert_y` is the **mouse's** own invert (raw aim ignores the game's, notes/kbm.md B2) |
| `CameraSpeed` | Aim Speed | slider | [1] `CameraSpeed` | 0.25-1.25 (`Camera_SpeedMin/Max`), default 0.75, 0.05 per step | No. `eatlead_kbm.sensitivity` is the mouse's |
| `VolumeFX` | Effects Volume | slider | [2] `FX_Volume` | 0-1, default 0.75, 0.05 per step | No (`apu.gain` / `apu.mute` were left out on purpose) |
| `VolumeMusic` | Music Volume | slider | [3] `Music_Volume` | same | No |
| `VolumeVO` | VO Volume | slider | [4] `VO_Volume` | same | No |
| `VolumeUI` | UI Volume | slider | [5] `UI_Volume` | same | No |
| `DisplayGamma` | Gamma | slider | [9] `GammaLevel` | default 0.40, 0.05 per step (ends not measured) | No (PC Settings has no brightness row) |
| `ControllerLayout` | Controller Layout | opens `DG_ControllerLayout` (360 pad picture with action labels) | - | - | No |
| (ours) `PcSettings` | PC Settings | opens our panel (`PatchOptions`) | - | - | - |

**In the group but not in the menu:**
- [6] `DifficultyLevel`: set by New Game's `DG_SelectDifficultyLevel`, read by the AI and health scripts.
- [7] `CameraSensitivity`: no reader anywhere in the data, so it is unused. notes/kbm.md calls the "Aim Speed" row
  `CameraSensitivity`, which is wrong: that row is `CameraSpeed`.
- [8] `DisplayHUD`: debug only. Its label is "7: Display HUD", and it is not a row.

**Defaults** in the data (in index order): 1, .75, .75, .75, .75, .75, 0, 0, 1, 0.
- At boot, `OnProfileResetPlatform` puts gamma at 0.4 and sets the difficulty.

**The game has no** vibration, subtitle, difficulty, brightness-apart-from-gamma or layout-remap option. Vibration and the
stick dead zones are already PC Settings rows (`hid.*`). Subtitles don't exist (notes/fov-subtitles.md).

**The screen's behaviour (static, then verified):**
- **On show:** each row is set from the profile, and gamma is applied (console op 14).
- **While on the screen:** the profile is not changed.
  - Gamma previews live: every step runs console op 14 (seen: `GAMMA set 0.45`, then `0.50`, before any accept).
  - Volumes and camera are not previewed through the profile.
- **B with no change:** closes at once.
- **B with a change:** `DG_YesNo` "Would you like to accept these changes?".
  - **YES** writes the 7 values (`gcDoSetValue` on each `gcValGameSetting`), then runs
    `MemCardWait(EnumMemCardOps.ProfileSaveOverwrite)` (save op 14, `DG_MemCardWait`). That rewrites `Profile1`, 6 ms after YES.
    It then runs `AudioSetupFromProfile` (volumes) and console op 14 (gamma).
  - **NO** throws the changes away.

## 2. Storage, application, and whether our code can touch them

**In memory (static, verified):**
- The save-game singleton is `sg = [0x824FA3B0] + 0x1880`. The current profile is `([sg+0x54])[ [sg+0x34] ]`.
- Its group arrays are at `profile + 0x230`. `GS_Profile_Options` is group 0, an array of 10 big-endian floats in the order of the table above.
- Every profile read goes through **`0x821A3250(profile, &handle)`** (3 callers; one is `gcValGameSetting::Get` `0x82216D28`).
  - `handle` is `{group def handle, member handle}`.
  - The index is the low 16 bits of the member handle (`0x820E4750`).
  - The set is `gcValGameSetting` vtable slot 27 (`0x82216F60`).

**On disk:**
- `Profile1` (4100 bytes) holds every `GS_Profile_*` group, **bit-packed**. 0.85 and 0.6 do not appear as floats anywhere in it.
- It is written only by the game's profile save (save op 14) and read by the profile load (save op 13, then 3, at the first A on the main menu).
- Before that load, the profile holds the defaults. Verified on a second boot with the run's user folder:
  - Before the load: 1 / .75 / .75.
  - After op 3: -1 / 0.3 / 0.8, exactly what was saved.

**How each one is applied:**

| Setting | Who reads it | Takes effect |
|-|-|-|
| Invert, Aim Speed | Camera script (`Input_CamHeading`, `Input_CamPitch`, `CalcPitch`, `GetAimAssistValue`) | Every frame, so at once. |
| Gamma | Console op 14 → `0x820B1330`: `f32 [0x82411674] = v`, `u8 [0x8244DDF7] = 1`. `0x820E3C38` turns that into a 256-entry ramp and calls the D3D gamma-ramp setter `0x822709F8` | Next frame. The SDK's presenter applies the guest gamma ramp (`xe_apply_gamma_ramp` in `command_processor.cpp`), so it works on PC. Note: the autoplay screenshot is taken before the presenter, so it does not show gamma. |
| 4 volumes | The `AudioSetupFromProfile` script: per group (FX, Music, VO, UI, UI_FX), `AudioGroupVolumeSet` runs `gcDoAudioBusOp` (op 3 then op 6) over bus ranges `AudioGroup*_1st..last` | Only when that script runs: Options YES, boot (bus ops before the title), and after cinematics (`MGR_CinematicVO`). Cinematic ducking also reads FX and Music. |

**Can our code read and write them safely, live, mid-level?**
- **Read:** yes, any time after the profile load: plain loads from guest memory. Before the load they are the defaults.
- **Write the in-memory value:** yes, verified.
  - The probe wrote Aim Speed = 0.3 from the game thread (frame callback) 4 s into level 1.
  - Pause → Options showed it, YES saved it (with Invert and FX also changed there), and the next boot loaded -1 / 0.3 / 0.8.
  - No damage to `Profile1`: it was saved by the game's own code and loaded cleanly.
  - Do the writes on the game thread, so they cannot interleave with the background save worker serialising the profile.
- **Persist:** only through the game's own profile save. We have no way to trigger it without running a script op from C++
  (the YES path's `MemCardWait` `gcDoFunction`), which nothing in the port does yet. Writing `Profile1` ourselves is out:
  it is a packed format, and a damaged profile makes the slot unloadable (notes/save-slots.md).
- **Apply live:** camera works by itself. Gamma is two stores (exactly op 14's). **Volumes need either:**
  - to run the game's `AudioSetupFromProfile` `gcDoFunction` op object (recognised while the `.gam` loads, as quit recognises its ops) from a
    game-thread hook, or
  - to call the native bus-volume code behind `gcDoAudioBusOp::Execute` (`0x8220D450`, op 3) ourselves.

  Neither has been tried. This is the main risk.

## 3. Routing Options to PC Settings

**Entry points (static):** exactly two retail `ShowDialog(DG_Options)` ops reference `DG_Options` (GUID `d8953afaa872de3e`):
- the pause menu's Options row: `.gam` 0x265F320, the one `PatchOptions` already copies;
- the main menu's Options row: front end map, the ShowDialog around 0x645B74.

Every other reference is inside `DG_Options` itself. Our PC Settings row is a third (patched) one.

**Options for the hook, lowest risk first:**
1. **Consume the op in a `dialog_ops` listener (recommended).**
   - `OnOptionsRow` already does this for the PC Settings row: the game shows nothing and the menu stays up with the row
     focused.
   - Recognise the two retail ops either:
     - by stream position while the data loads, as `eatlead_quit` does (positions shift with the quit patches; `quit_data`
       already computes them); or
     - by the op's dialog reference (`op + 0x4C`), compared with the one in `PcSettingsOp()`, which also targets `DG_Options`.
   - No data changes at all. The pause menu memory corruption came from *growing a dialog* (instance size); this grows
     nothing.
2. Retarget the rows' ShowDialog in the data: more patched bytes, and a new `quit_outputs.sha256`, for no gain.
3. Hook `DG_Options` OnShow and hide it again: the dialog would flash and its OnShow side effects (gamma) would run. No.

**What the player gets:**
- **Main menu:** Options → (first time only, the retail profile load `DG_MemCardWait`, which runs before the ShowDialog) → PC Settings.
  B / Esc / Back closes it and leaves the main menu with Options focused (expected: the same mechanism as suite O; not yet run for the main menu row itself).
- **Pause menu:** Options → PC Settings over the paused level, as the PC Settings row does today (suite P).
  - Closing returns to the pause menu.
  - The drain stops the closing B from resuming the game.
- **Keyboard:** Esc inside the panel is Back (the panel takes it). After it closes, PR #35's rule applies again (Esc backs out in the front end and is START in levels).
- **Controller:** unchanged from today's panel (D-pad and stick repeat, the A that opened it ignored).
- **Fallback:** a setting, for example `eatlead_settings_menu.options_opens_panel` (default true). Off gives the retail Options with
  the PC Settings row at the bottom (today's behaviour). Keep `PatchOptions` for that, and so that a bug can be worked around
  without a release.

## 4. What must stay in the game's UI

- **Controller Layout** (the 360 pad picture, `DG_ControllerLayout`; the glyphs feature watches it). It is reachable only from retail
  Options, so routing would hide it. Choices:
  - **(a, recommended)** a PC Settings action row, "Controller layout", that:
    - closes the panel;
    - lets the next `DG_Options` show through once;
    - drives the game there with synthetic presses (A on Options, 7 × Down, A), as resume already does.

    B then backs out through the retail screens.
  - (b) An ImGui page listing the actions, without the picture.
  - (c) Drop it.
- **Difficulty:** stays where it is (New Game). Changing it mid-campaign would be a new feature, not a merge.
- **Storage device / sign-in / save prompts** (`DG_Memcard*`): automatic flows, not options, and not touched.
- **Achievements:** the game has no achievements screen in Options (`DG_Achievements` is a debug screen: "Clear All (PC only)").
- **`DG_Options_Debug`, `DisplayHUD`:** debug only. They stay hidden.

## 5. Recommended plan, effort and risk

**Decisions for Dan:**
- **D1. Source of truth.** One of:
  - **(recommended) our config:** options are global across save slots, and we never write the profile. On the first run, the
    player's current values are imported from their loaded profile.
  - **the profile:** options per slot, as on the 360. This needs the unproven save-op call.
- **D2. Invert.**
  - **(recommended)** one row "Invert vertical aim" that sets the game's (controller) and `eatlead_kbm.invert_y` (mouse) together;
  - or two rows.
- **D3. Controller Layout:** (a), (b) or (c) above.

**Plan (with D1 = config):**

| Step | What | Days |
|-|-|-|
| 1 | **Volume spike first:** run the `AudioSetupFromProfile` op (or the bus op natively) from a game-thread hook. Check with a bus-op log that the four groups change, and listen on the PC. If it fails, step 3 falls back to applying volumes at the next natural point (cinematic end, level load), with a "takes effect at the next checkpoint" tag. | 1-1.5 |
| 2 | Settings `eatlead_game.invert`, `aim_speed`, `fx_volume`, `music_volume`, `vo_volume`, `ui_volume`, `gamma`, with the game's defaults (and in `kTitleSettingDefaults`). **Read override** in a hook on `0x821A3250`: group 0, indices 0-5 and 9 return our values. Everything that reads options then sees them: camera, gamma at load, `AudioSetupFromProfile`, cinematic ducking, and retail Options when the fallback is on. One-time import of the loaded profile's values (when the config has none) after the first save op 3. | 1-1.5 |
| 3 | Live apply on change, on the game thread (frame callback): gamma = the two stores; volumes = the step 1 mechanism. | 0.5 |
| 4 | Rows: Audio (four volumes, new page or in Game), Display (Brightness), Controls (Invert, Controller aim speed). Our own labels in five languages (the game's own `.loc` labels are an option if read at run time; don't copy game text into the repo). Unit tests in `settings_menu_logic_test`. | 0.5-1 |
| 5 | Routing listener + fallback setting, and D3. | 0.5-1 |
| 6 | Suite, mutation tests, review and re-review. | 1-2 |

**Total about 5-7 days.**

**Risk:**
- Routing: low (the mechanism is in production).
- Camera and gamma: low (verified addresses; the game's own op does the same stores).
- **Volumes: medium until step 1 passes.**
- Read override: low. It is read-only, filtered to one group, and cannot corrupt the profile. Its cost is a few compares on the
  camera's per-frame reads.
- One trap: if the fallback is on **and** the override is on, retail Options would show our values and its changes would not
  stick. The switch must turn both off together.

**With D1 = profile instead:**
- Step 2 becomes "write the profile on the game thread".
- Add "run the game's `MemCardWait(ProfileSaveOverwrite)` op when the panel closes after a game-option change". That is another
  script op from C++. It shows the game's own saving message, mid-level too, as retail YES does.
- About +1 day and more risk. Per-slot options fall out for free.

## 6. Testing it headless

Extend `settings_menu_suite.sh`, with its own config and output folder per run as the suite does now:
- **Routing (M, Q):**
  - main menu → Options and pause → Options;
  - expect `settings_menu: opened (Options row)` and the op consumed;
  - **no** `Show( DG_Options` (needs `eatlead_resume.debug_log`);
  - after closing, Down + A reaches the next menu item.
- **Override (G):**
  - change Aim Speed and Invert in the panel mid-level;
  - a debug log line in the override hook shows the camera script's reads returning the new values.
  - Cross-check with the fallback switched on in a second boot: retail Options' YES writes our values (`gcValGameSetting` set log),
    as probe B showed.
- **Gamma:** the log shows `[0x82411674]` = the new value and the dirty flag cleared by the next frame. Look on the PC (D3D12); the
  autoplay screenshot cannot show it.
- **Volumes:** dummy audio is silent, so log the bus ops' targets and values. Listen once on the PC.
- **Persistence:**
  - the values are in the config file, and the next boot's reads return them before and after the profile load;
  - **`Profile1`'s hash is unchanged** by any of this (it proves we never write it).
- **Mutation tests:**
  - the consume removed → `DG_Options` shows;
  - the override removed → G reads the old values;
  - the gamma store removed → the gamma check fails;
  - the fallback switch not also disabling the override → the fallback check fails.

**Probe recipe** (for whoever implements this; the probe itself was deleted):
- Log-only `REX_HOOK_RAW` on `sub_82216D28` / `sub_82216F60` / `sub_820B1330` / `sub_8220D450`.
- A frame callback that dumps `[[[sg+0x54]+4*[sg+0x34]]+0x230]` floats 0-9.
- Knobs read from environment variables. A `SettingOwner` declared in a new file wasn't registered, so its command-line settings
  were "unknown".
- Runs: A (front end: change, YES, reopen with no change), B (level: host write, then pause Options, YES), C (reboot on B's user
  folder).

---

# Implementation (feat/one-settings-menu, 2026-12-11)

Dan approved the plan above with D1 = our config, D2 = one invert row, D3 = (a), and asked for a fallback setting
"Use the game's own Options screen" (default off). **D3 changed after the third review:** the Controller layout row
(D3 a) failed review three times and was removed from this PR (see "Controller layout: removed" below); a pad layout
page of our own, which never touches the game's Options screen, comes in a later PR. Code: `port/src/eatlead_game_options.{h,cpp}` (the game side),
`eatlead_game_options_logic.h` (no SDK; `port/tests/game_options_logic_test.cpp`), the rows in
`eatlead_settings_menu_rows.cpp`, the routing in `eatlead_settings_menu.cpp` (`OnOptionsRow`).

## Step 1: can the volumes change live? Yes, with one exception

- **How:** the game's own `AudioSetupFromProfile` script function is rerun. Its reads go through the read override, so it
  sets every bus of the four groups to our values (seen in the log: 17 effects buses, 3 music, 7 voice, 2 interface,
  each through the native bus volume setter `0x820EA9E8`).
- **The call:** a `gcDoFunction` op (vtable `0x8200AF40`, Execute `0x82212D60`; +0x0C function handle, +0x10 a
  four-slot argument array, +0x14/+0x18 the constructor's self links, the low bit of +0x18 set). The game's own calls
  live in map data, so the port copies the first one it sees (the front end's, at boot) into a 4 KiB block of its own
  (system heap) with an empty argument array. Execute looks the function up by its handle every time and does nothing
  when the handle no longer names it, so the copy cannot outlive what it calls. Found by the function's own text
  (`ToString`, once per function handle, at most 4096 handles; the search ends once found).
- **When:** Execute needs a running script context (`[0x824FA3A8]`, which it dereferences without a check). The world
  tick has none (tried: the guard refused every time), so the world tick only marks the volumes pending, and the next
  `gcDoFunction` the game runs runs ours first, inside the game's own script processing.
- **Measured (headless, dummy audio, bus setter log):** on the main menu the change applies 1 ms after the setting
  changes. In level 1's **pause menu nothing runs a script function while it sits idle**, so a change made there applies
  when play resumes (14 s later in the test, the time spent in the panel). The volume rows' help text says so ("from the
  pause menu: when you go back to the game"). The game also reruns its own setup after every map load and after
  cinematics, reading ours.
- Not heard yet: dummy audio is silent. **Listen on Windows** (below).

## How it works

- **Settings** (`eatlead_game.*`, global, the same in every save slot): `invert_aim`, `aim_speed` (0.25-1.25),
  `effects_volume`, `music_volume`, `voice_volume`, `interface_volume` (0-1), `gamma` (0-1, default 0.40),
  `use_game_options_screen` (false), and the hidden `carried_over` and `debug_log`.
- **Reads:** a hook on `0x821A3250` answers GS_Profile_Options indices 0-5 and 9 (group 0, compared by its handle) with
  ours, clamped to the game's ranges (a hand-edited config cannot feed it anything its sliders could not). Indices 6-8
  (difficulty, unused, debug HUD) are never touched. The other caller of `0x821A3250` (`0x822326F0`) reads two handles
  of its own; it never asked for one of ours in any run.
- **The profile is never written.** Proved three ways: (1) a profile the game *created* while our music was 0.2 holds
  0.75 (the game's serializer does not read through the override); (2) `Profile1`'s hash is the same after two boots
  that change every option (suite H); (3) the port has no write to profile memory at all.
- **Gamma:** applied by the game's own two stores (`[0x82411674]` = value, `[0x8244DDF7]` = 1); the present path
  rebuilds the ramp the next frame (the flag is seen cleared). A hook on the setter `0x820B1330` makes every gamma the
  game sets (boot, profile load) ours too.
- **Invert (D2):** one row, `eatlead_game.invert_aim`, for the controller (the game's Invert Aim Pitch, through the read
  override) and the mouse. Raw (direct) mouse aim bypasses the game's invert, so it applies `InvertPitch()` itself;
  stick aim goes through the game's camera script, which now inverts it, so the mouse layer no longer adds its own
  (before, stick aim with both on inverted twice). With the game's own screen, the mouse follows the profile's invert.
  `eatlead_kbm.invert_y` stays registered (hidden) so old configs load, and is read once by the carry-over.
- **The carry-over (once):** at the first world tick after the profile loads (save op 3, or op 14 when a new player's
  first A creates it), each option the player has not set themselves (setting still at the default layer) is copied from
  the profile; then `carried_over = true` and the config is saved. **Invert migration: if either the profile's invert
  or the mouse's old `invert_y` was on, `invert_aim` is on.** Reason: a player who inverted one most likely wants
  vertical aim inverted; a wrong guess shows at the first look up and is one row to fix, while silently dropping an
  inversion they chose would not be noticed until it annoys them. Only values the player has not set are copied, so a
  choice made in a session where the profile was created rather than loaded is never replaced by the profile's later.
- **Routing:** `OnOptionsRow` (the dialog-op listener that already served the PC Settings row) classifies every
  ShowDialog by its text: `DG_Options` opens PC Settings and consumes the op, so the menu behind keeps Options focused.
  No menu data is patched for this (PatchOptions and its row are unchanged, for the fallback).
- **The core promise:** the port never writes `Profile1`, and from PC Settings, the main menu or the pause menu the
  player never reaches the game's live Options screen (on which a change asks "accept these changes?" and YES makes the
  game save its profile). Only the player's own choice of the fallback below gives that screen back. The routing's
  decision is `DecideShow` in `eatlead_game_options_logic.h`, unit tested and mutation tested (below).
- **Where the game's Options could still show** (checked by reading the code; the intercept has no timeout and no
  state):
  - **The fallback** (`use_game_options_screen = true`): by design, the player's choice. Then the game's screen and its
    profile save are the game's own, as on the 360.
  - **A ShowDialog op whose text cannot be read:** `OpText` returns nothing when the op's printer function does not
    resolve, and an op with no text is let through (fails open). Every `DG_Options` show in every run had its text; the
    printer is the op class's own vtable entry, so a different result would mean a different op class.
  - **A show that does not go through `gcDoUIShowDialog::Execute`** (`0x82259630`, the dialog-op hook): none is known.
    The main menu's and the pause menu's Options rows, and the PC Settings row's clone, all use it (suites O, P, F).
  - **The dialog-op listener not registered:** `settings_menu::OnTitleLaunch` adds it; `dialog_ops::AddListener` drops
    listeners past 8 without a word, and there are 4 (quit, glyphs, resume, settings menu).
- **Controller layout: removed (third review, notes/review-one-settings-menu-3.md).** The game's Controller Layout screen
  (the 360 pad picture) is the eighth row of the game's Options, so with Options routed to PC Settings it is not
  reachable. The row that walked there through the game's live `DG_Options`, its guard on the way back (B alone until
  that screen closed) and their help text were removed: each review found another way past the guard (third review W1:
  a press during the walk left the live Options unguarded and Profile1 was written; S1-S3: soft-locks). A pad layout
  page of our own, drawn by the port and never opening the game's Options, comes in a later PR. The game's own
  Controller Layout screen is still there on the fallback (and the glyphs' keyboard panel over it, `quit_suite.sh` C).
- **Fallback (`use_game_options_screen`):** turns off the routing, the read override and the gamma override together
  (one setting, so they cannot disagree), and hides the seven rows. Options shows the game's dialog with PC Settings at
  its bottom, as before. Switched while running, it reapplies gamma and the volumes from the profile.
- **Pages:** a new **Audio** page (between Graphics and Controls): the four volumes and *Mute in the background* (moved
  from Game). **Display:** Brightness. **Controls:** Invert vertical aim (replaces *Invert mouse Y*), Controller aim
  speed. **Game:** Use the game's own Options screen. *Reset all* now includes the game's options
  (its help text says so).

## Tests

- **Unit:** `game_options_logic_test.cpp` (indices, clamping, the carry-over and invert migration in all four cases,
  which values are carried; `TestIntercept`: `DG_Options` by its exact name, the routing decision for the game's
  Options, the fallback, the PC Settings row and every other dialog); `settings_menu_logic_test.cpp`
  (`TestGameOptionRows`: the rows, steps and ends, no Controller layout row, the fallback hiding them; `TestStrings`
  now also fails on a row or help string no row uses).
- **Headless (`settings_menu_suite.sh`):** O and P (main menu and pause: Options opens PC Settings, the op is consumed,
  the game's dialog never shows, the held A/B stay in the panel, Options still focused); F (fallback: the game's dialog
  shows, reads the profile, PC Settings row works, nothing of ours applied); N (quit items off, on the fallback); G
  (every option takes effect and is read back by the game; config written); H (carry-over with migration and a kept
  player value; Profile1 hash unchanged over two boots). (Runs Y and Z, the Controller layout walk and its guard, were
  removed with the row.) A, W, V, K: page and row
  counts updated (Audio page, *Mute in the background* moved). `quit_suite.sh` C now runs on the fallback (it tests the
  glyphs on the game's own Controller Layout); `prompts_suite.sh` X checks that Esc closes PC Settings.

## Results (Linux, headless, 2026-12-11)

(These results are from before the Controller layout row was removed; see "Third review" at the end for the run after.)
- Unit tests: all pass (`run_unit_tests.sh`).
- `settings_menu_suite.sh` A I R L T C O P F N G H Y M W V K: all pass (F, H and M needed test-side fixes on the first
  pass: a marker window, toml++ writing 0.6 as 0.59999999999999998, and M forcing keyboard and mouse on).
- `prompts_suite.sh`, `quit_suite.sh`, `flow_suite.sh`, `skips_suite.sh`, `slots_suite.sh`: all pass.
- **Mutation tests** (one guard broken at a time, rebuilt, the run that should catch it):

  | Guard broken | Caught by |
  |-|-|
  | Options never replaced (consume) | O |
  | Replaced even with the game's own screen | F |
  | Read override keeps the game's value | G |
  | Read override ignores the fallback | F |
  | Read override ignores the group | G (the game crashed: other groups' values were replaced) |
  | Gamma stores removed | G |
  | Pending audio setup never run | G |
  | Carry-over ignores what the player set | H |
  | Carry-over at every start | H |
  | Applied state not taken from the setting at start (spurious apply with the game's screen) | F |
  | Raw mouse aim ignores invert | M |
  | Stick mouse aim inverts as well (twice) | M |
  | Gamma setter override removed | H (added after it first survived: the profile load sets the profile's gamma, and without the override brightness silently went back to it) |
  | Logic: clamping, NaN, both halves of the invert migration, which values are carried, the index map, the routing decision (third review: 10 of 10, below) | unit tests |

  Not mutation-tested, by design fail-safe: the script-context check before our audio setup call (ours only ever runs
  inside the game's own `gcDoFunction`, where a context exists), and the 4096-handle cap on the function search.

## Needs a look or a listen on Windows (not possible headless)

1. **Volumes:** on the main menu, move each of the four volume sliders and listen: effects (menu/world sounds), music,
   voice, interface (menu clicks). In a level, change music in the pause menu, resume: the music level changes then.
   After a cutscene and after a level load the levels must stay as set.
2. **Brightness:** step it from 0% to 100% on the main menu and in a level; the picture must get brighter at once (the
   autoplay screenshot is taken before the presenter, so it cannot show this). Check that it survives alt-tab,
   switching window mode, and a restart.
3. **Options** with a real pad and with the keyboard, from the main menu and a level's pause menu: PC Settings opens,
   the game's Options never shows, and closing PC Settings leaves the menu as it was.
4. **Invert vertical aim** with mouse **Direct** aim, mouse **Through the stick** (must invert once, not twice) and the
   controller.
5. **Upgrade (review R3):** over the current playtest build with a save whose game Options were changed (not the
   defaults: e.g. music 55%, aim speed 0.85, invert on): the first start carries them over (sound and brightness
   unchanged), and `eatlead.toml` gets the `[eatlead_game]` section. Check the log's `carried over from the profile`
   line holds those values, not the defaults (0.75 / 0.75 / off): the carry-over runs at the first world tick after
   save op 3 and assumes the profile is in memory by then (it was in every headless run); on a slow disk it might not be.
6. **Volume change during a cutscene (review R4):** pause in a cutscene, change a volume, resume. The rerun of the game's
   `AudioSetupFromProfile` sets every bus of the four groups and may undo the cutscene's ducking of effects and music until
   the game's own next setup. Listen for effects or music jumping up for the rest of the cutscene.

## Wiki changes needed (not pushed; the wiki is Dan's to publish)

**PC-Settings.md**
- *Opening it:* replace steps 1-2 with "From the main menu or the pause menu, choose **Options**. PC Settings opens."
  Replace the screenshot comment `options-pc-settings-row.png` (the game's Options with the PC Settings row) with one of
  PC Settings opened from the main menu.
- *Display* table: add **Brightness** | "The game's gamma: higher is brighter. Changes straight away." | 40%.
- New section **Audio** (after Graphics): **Effects volume**, **Music volume**, **Voice volume**, **Interface volume**
  (menu sounds) | "Changes straight away. From the pause menu, when you go back to the game." | 75% each; and **Mute in
  the background** (moved from Game) | "No sound while another window is in front." | On.
- *Controls* table: replace the **Invert mouse Y** row with **Invert vertical aim** | "Up looks down, with the controller
  and the mouse alike." | Off. Add **Controller aim speed** | "How fast the right stick turns the camera. The mouse has
  its own sensitivity." | 0.75x.
- *Game* table: remove **Mute in the background**; add **Use the game's own Options screen** | "Options opens the game's
  original screen again, with PC Settings at its bottom. Volume, brightness, aim speed and invert then come from that
  screen and are kept in each save slot." | Off. Change **Reset all PC settings** to "Puts every setting in the menu back
  to its default, the game's own options included. Your saves are not changed."
- Add a line under the intro: "The game's own options (volumes, brightness, aim speed, invert) are here too, the same in
  every save slot. The first time you play this version, your old values are copied over from your save."

**Controls.md**
- *Changing keys* step 1: "In the game, open **Options** (PC Settings opens)."
- *Mouse settings*: replace "invert mouse up and down" with "invert vertical aim (the controller and the mouse
  together)", and replace the paragraph "With **Direct** mouse aim ... Use **Invert mouse Y** in PC Settings instead."
  with "**Invert vertical aim** inverts the controller and the mouse together, with either mouse aim."
- After "PC Settings has no page for changing the controller's buttons." add "A page showing what each controller
  button does is coming in a later version."

**Other pages** that go through Options to PC Settings (as of today): Troubleshooting.md line 92 ("Open **Options**,
**PC Settings**, **Display** ..."), Updating.md line 48 and Reporting-a-problem.md line 27 ("open **Options**, then
**PC Settings**, then the **Updates** page"): drop the PC Settings step ("open **Options** (PC Settings opens), then the
**Updates** page").

## Review fixes (2026-12-11, notes/review-one-settings-menu.md)

(History. The Controller layout row, its guard, runs Y and Z and their tests named in this section and the next were
removed after the third review; see the end of this file.)

- **R2:** merged origin/main (PRs #40 disc icon, #41 Report a problem) with a merge commit. Seven conflicts, all both
  sides added; kept both. `settings_menu_suite.sh`: both sides had added a run F; ours (the game's own screen) keeps F,
  #41's fallback-folder report run is now **D**. No page or row count had to change: #40's *Game icon from your disc*
  row (Display) is registered on Windows only, so it is hidden on Linux where the suites run, and #41's *Report a
  problem* row is on the Updates page, which no run of this branch walks by count (#41's own E and D reach it with LB
  from Display and Up from the top, neither of which the Audio page moves). On Windows, Display has one row more below
  Brightness, so runs that count Up from the top of Display (G, H1, W) would land one row off there; the suites do not run on Windows.
- **R1:** the guard above, run Z, the Y checks, `TestLayoutGuard`, the help text.
- **R3, R4:** items 5 and 6 of the Windows list.

### Checked on Windows (2026-12-11, Release build of this branch, own roots and config, autoplay pad presses)
- **R1, main menu** (the Z script): B closed the layout (`Hide` 16 ms after B: "closed; only B reaches the game's
  Options"), Up x4 and Left x4 did nothing, B closed the game's Options without `DG_YesNo` ("back on the menu"), the A
  meant for YES opened PC Settings. No op 14 after the walk. The game ran a second Hide (`<TempObject1>.Hide(`) 0.5 s
  after the first, inside the 1 s window: one press closing one screen is what keeps it from counting twice.
- **R1, level 1's pause menu:** the same, plus START on the game's Options: swallowed, nothing happened. No op 14.
- **R1 with the keyboard: not checked.** Autoplay's keys never reached the game (`keys 0000`): the window was not in
  the foreground, and nothing was done to bring it there. Item 3 of the list above stays.
- **R3:** main's build (2b13a5a), new player, the game's own Options: invert on, aim speed 0.85, music 0.55, YES (op 14).
  Then this branch's build over the same user folder, no config file: `carried over from the profile: invert true
  (profile -1, mouse false), aim speed 0.85, effects 0.75, music 0.55, ...` 15 ms after save op 3, and the config got
  them. One run on a fast disk; item 5 (a real upgrade over the installed playtest build) stays.
- R4 (listening) not done: needs ears.

## Second review fixes (2026-12-11, notes/review-one-settings-menu-2.md)

- **F1-F4:** the guard above (fails safe: B alone, no timeout, ends on evidence only; the walk's DG_Options let
  through by the show's own answer, no flag). **F5:** "Press B twice" (why: above). **F6:** run Z is now Z0, Z1, Z2.
- **Unit tests:** all 11 pass (VS clang). Mutation tests on the walk and guard logic: 28 changes, 28 caught, among them
  `>` to `>=` on the step timeout, each timing constant (settle, press gap, step timeout, seven Downs: the tests now use
  written-out milliseconds), the 60 s guard timeout put back (F2), any Hide counting (F1), another dialog ending the
  guard or not being counted (F3), the let-through in any state or never used up (F4), a player press while waiting for
  the layout screen, B or A or BACK let through, each piece of evidence missing or too broad. The old 1 s Hide window and
  the 60 s timeout no longer exist, so their `>` / `>=` cannot matter.
- **Checked on Windows** (Release build, autoplay pad input, own four roots and config, pc.lock; nothing sent to the
  desktop). In every run: the guard on until the last B, that B's Initiator Hide closed the game's Options, no
  `DG_YesNo`, no op 14 after the walk, the A meant for YES opened PC Settings from the menu.
  - Z1 (the review's run b, F1): B, B 0.22 s later. `<TempObject1>.Hide(` 0.5 s after the layout closed: "not a close".
    Then Up x4, Left x4, both sticks, both triggers, LB, RB, X, Y, BACK, START, Right, Down: nothing got through.
  - Z2 (run d, F2): 65 s on the layout screen, no change to the guard, then the same inputs.
  - E (run e): B the instant the layout screen showed.
  - Z0: the reviewer's repro with every input.
  - C (level 1's pause menu, flow_G's way in): no proxy and no TempObject Hide there; the game stayed paused the whole
    time (no false "back in the game"); the same result.
- F3 (a real storage or disconnect prompt) is covered by unit tests only.

## Third review: the Controller layout row removed (2026-12-11, notes/review-one-settings-menu-3.md)

Dan's decision after the third review (W1: Profile1 written through a press during the walk; S1-S3: soft-locks): remove
the row and everything that only existed for it, so the rest of the PR can merge; a button-map page of our own comes
later.
- **Removed:** the Controls row *Controller layout* (`Action::kControllerLayout`, `Effect::kControllerLayout`,
  `SetLayoutAvailable`); the walk and its guard (`LayoutWalk`, `LayoutStep`, `ClassifyHide`, the pad filter, the frame
  and map callbacks, `StartControllerLayout`, `OnDialogShown`, `OnDialogHidden`, `ClassifyDialog`); the strings
  `row.controller_layout` and `help.controller_layout` (five languages); their unit tests (`TestLayoutWalk`,
  `TestLayoutGuard`, `TestLetThrough`, `TestClassifyHide`, `TestWalkTimings`, the row's checks in
  `TestGameOptionRows`); suite runs Y and Z0/Z1/Z2.
- **Kept:** the Options intercept, the Audio page and volumes, Brightness, the one invert row, the carry-over, the
  fallback, and the #40/#41 merge.
- **The routing now** is `game_options::DecideShow` (`eatlead_game_options_logic.h`), called by `OnOptionsRow`; the
  Hide ops are no longer looked at.
- **Suite row counts:** none changed. The row sat after *Controller aim speed*, below every row G and H1 count down to,
  and every run that counts Up from the bottom of Controls (W, V, K) opens the panel with
  `debug_open_after_s`, where the row was hidden anyway.
- **Mutation tests of the intercept** (each mutant of `DecideShow` / `ShowsGameOptions` rebuilt with
  `game_options_logic_test`): 10 of 10 caught. The intercept removed (`DG_Options` let through), the fallback
  ignored, the fallback inverted, the name never matching, the name as a bare substring, an underscore ending the
  name, only the first mention looked at, the PC Settings row not opened, the row checked after Options, every dialog
  opening PC Settings. The call in `OnOptionsRow` itself removed: suites O and P ("Options opens PC Settings", "the
  ShowDialog is consumed", "the game's Options dialog never shows"), and the Windows check below.

- **Checked on Windows** (Release build of this change, clang, SDK step skipped; own four roots and config file,
  pc.lock, autoplay pad presses only, nothing sent to the desktop; `pause_on_focus_loss` off, because the window was
  not in the foreground and the level would pause itself):
  - Unit tests: all 11 C++ tests pass (`toml_config_test.sh` still cannot build on Windows: `-fPIC`).
  - A new player, Options from the main menu twice and from level 1's pause menu twice: each time "opened (the game's
    Options)" and the ShowDialog consumed; no read of the game's Options rows, no gamma set by it, no `DG_YesNo`, no
    `DG_ControllerLayout`; the only op 14 was the new player's own profile creation, before the first Options. Script:
    0 failures.
  - The intercept removed at its call (`OnOptionsRow` lets `DG_Options` through): the game's Options showed (its OnShow
    read options 0, 1 and 9 and set gamma), PC Settings never opened, and the script failed twice. Red, as it should be.

## Suite failures at 13ad5c2: both were the tests (2026-12-12)

- **Run G, "the game reads Invert Aim Pitch as inverted" and "Aim Speed 0.8":** the camera script first reads both
  options when the player gets control, after the level's opening. The run quit 10 s after the pause menu closed. On
  Windows with one or two games running the read came about 8 s after it; with three games starting together 18 to 24 s.
  Pausing 6 s after the load instead of 12 failed exactly these two checks, on 88e227e and 13ad5c2 alike, so the
  removed Controller layout row is not the cause. The run now waits for the read (up to 120 s). With the read override
  broken on purpose for these two options, the wait times out and the checks are red.
- **`quit_suite.sh` N, exit 5:** that is `xvfb-run`'s code for "problem while cleaning up temporary directory", not the
  game's (the game was still running and `timeout` gave 124). `run_game.sh` now writes the code from inside `xvfb-run`.
  On Windows the game keeps running after NO on both commits.
