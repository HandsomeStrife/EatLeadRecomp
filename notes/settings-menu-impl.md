# PC Settings menu: implementation, milestone 1 (feature/settings-menu, 2026-12-08)

The design is notes/settings-menu.md on feature/settings-design. Decisions taken there and confirmed by the manager:
- the entry goes inside the game's Options;
- window mode and the frame limit are in the menu;
- "Restart now" is allowed in a level, after a checkpoint warning.

This milestone is the panel itself. The Options row comes after PR #4 merges. Until then
`--eatlead_settings_menu.debug_open_after_s=N` opens the panel N seconds after the front end loads.

## Files
| File | What |
|-|-|
| `port/src/eatlead_settings_menu_logic.{h,cpp}` | The model, with no SDK: pages, cursor, toggles / choices (one choice may set several settings) / sliders (linear, log, inverted) / bindings / actions, advanced rows, confirms, capture state, reset, restart-pending count. `PadNav`: button edges, D-pad and stick repeat (0.4 s, then every 0.08 s), a button held at open is ignored. |
| `port/src/eatlead_settings_menu_rows.cpp` | Every row (section 1 of the design). A row whose setting is not registered is hidden, so the FOV row (feature/fov-subtitles) and the presenter rows (`present_effect`, sharpness, FSR passes) appear when those land, and D3D12-only rows are hidden on Linux. |
| `port/src/eatlead_strings.{h,cpp}` | About 150 strings in English, French, German, Italian and Spanish. The four translations are drafts that need a native speaker's check. |
| `port/src/eatlead_settings_menu.{h,cpp}` | The SDK side: registry backend, input isolation, drawing, key capture, restart, debug opener, `Open(Origin::kOptionsRow)` seam. |
| `port/src/eatlead_title_defaults.h` | main.cpp's title defaults, shared so Reset goes to our values. |
| `port/tests/settings_menu_logic_test.cpp` | Unit tests against a fake backend (strings complete in 5 languages, navigation, every control, visibility, bindings, reset to our defaults, locks, restart and confirm, PadNav). |
| `port/tests/headless/settings_menu_suite.sh` | Headless runs A I R L T C (below). |

Small edits outside the new files:
- `main.cpp`: register the settings, `InitUi`, `OnTitleLaunch` after the other pad filters.
- `eatlead_kbm.cpp`: no raw-aim camera writes and a centred stick while the menu is open.
- `CMakeLists.txt`: the sources, and the toml++ include.

## How it works
- **Values:** written at the runtime layer and saved to `app.config_file` after every change.
  - **Held settings:** `kernel.user_language`, `gpu.d3d12.render_target_path` and `eatlead_quit.menu_items` cannot
    change while the game runs (`kLockedInGame` / `kInitOnly`). The menu keeps them, shows the value that will apply,
    and writes them into the config file after each save. The SDK's Save leaves them out, because they are still at
    the default layer.
  - The next start then loads them with the rest of the config, before they close. A separate next-start file was
    tried first. It cannot work: the SDK loads the config after `OnConfigure` and closes `kInitOnly` settings before
    `OnInit`, with no hook in between.
- **Default:**
  - for a setting in `kTitleSettingDefaults`, the menu writes that value at the runtime layer (the port-only fallback
    for review-sdk D3);
  - for any other setting it calls the registry's Reset, so the saved entry disappears;
  - bindings reset to the `kBindingConfigs` defaults.
- **Restart now:** `rex::app::RequestRestart()`. The SDK starts the new process after shutdown completes, so the two
  never overlap.
  - From the front end it restarts at once.
  - In a level (`game_state::InGameplayMap()`) it shows "Progress since the last checkpoint will be lost", A or B.
- **Input isolation:** the menu's pad filter is added last (after autoplay, KBM and the glyphs), so it sees every
  press, keys included.
  - While the menu is open, the filter turns presses into menu commands and gives the game a connected, idle pad.
  - After the menu closes, it keeps the pad idle until every button is up, so the B that closed it never reaches the
    game.
- **The front end's attract movie:**
  - **Problem:** the attract movie starts after about a minute without input (`HandleAttractTimeoutUpdate` /
    `UI_Var_AttractTimeout` in the front-end script). With the menu open the game sees no input, so it started behind
    the menu.
  - **Fix:** in the front end, the open menu gives the game a 0.3 s right-stick nudge every 20 s. The menus ignore it,
    and it resets that timeout.
  - **Measured headless at the main menu:** with no input, the attract started after 56 s. With a right-stick or RT
    tap every 20 s it never started in 4 minutes, and no dialog opened.
  - **Rejected:** zeroing the per-pad idle counter (`+0x830`, 600 Hz ticks) did not stop it.
- **Keyboard:**
  - With the KBM layer on, keys reach the menu as pad buttons. The panel calls `SetNextFrameWantCaptureKeyboard(false)`
    every frame, otherwise a focused ImGui window marks the keys handled and the KBM layer never sees them (found in
    the lavapipe run).
  - With the KBM layer off (`eatlead_kbm.mode = pad`), ImGui's own keys are used: arrows, Enter, Escape, Delete,
    Page Up/Down.
  - The mouse: a click points at a row, a second click acts, a click on a value's left or right half steps it, and a
    right click resets.
- **Key capture:** the SDK's `IKeyCapture`, created on the UI thread and polled every 50 ms by a small pump.
  - Cancel: Escape held, or LT and RT held. A capture also ends after 10 s.
  - A pad B cannot cancel, because a key bound to B reaches the pad filter as B. Pad commands are ignored while
    capturing.
  - Pad buttons captured as keys are refused.
- **Prompts:** pad letters, or in keyboard and mouse mode the first key of each binding. Back shows START's key (Esc),
  not B's (E).
- **Language:** `TitleRuntime::GetUserLanguage()`, the same resolved value the game uses.

## The "verify" items, settled
| Item | Result |
|-|-|
| Window mode / monitor | Live: the SDK watches them (`WatchWindowSettings`). Seen headless: "Exclusive fullscreen mode 1280x720 @ 0Hz". On Xvfb that 0 Hz mode then starved the game's frame pacing. It's an Xvfb artefact, but the tests avoid that row. |
| Anisotropic filtering | Live: read when sampler parameters are built, per draw (`texture_cache.cpp`). Tagged Now. |
| Frame limit | Live, and it does not change the game's speed: it only paces the host present thread (`present_thread.cpp`). Choices are Off / 30 / 60, and the help text says so. |
| `gpu.vsync` | **Left out of the menu.** It is not a present vsync: it paces the guest's vblank interrupts, which the game's frame timing counts (notes/60fps.md). Headless, the game kept 10 ticks per frame with it off and ran faster when the CPU allowed (about 37 against 34 fps here, CPU-bound), so on a fast PC the game would run faster than real time. |
| Allow tearing | Read when the swap chain is made: tagged Restart. |
| Decal depth fix, letterbox | Read per draw / per paint: Now. |
| Attract movie with the menu open | It started behind the menu; fixed with the nudge (above). |
| Two processes on restart | Not possible: `RequestRestart` starts the new one after shutdown. |
| `DG_Options` row count (`NumItems`) | Deferred to the Options row hookup (after PR #4). |

## Tests
- `port/tests/run_unit_tests.sh`: `settings_menu_logic_test` passes.
- `settings_menu_suite.sh` (headless, null GPU, autoplay presses through the pad filter chain):
  - **A:** change, reset to our default, close, config file contents.
  - **I:** input isolation.
  - **R:** restart with a held setting (the language): the new process runs in French.
  - **L:** the confirm in a level.
  - **T:** 4 minutes idle at the main menu with the menu open.
  - **C:** key capture: add K, remove it, a capture that times out, reset.
  - Results: all 32 checks pass.
- **Mutation tests:**
  - The isolation line removed (the game keeps the real pad): I fails, with 2 dialogs opened behind the menu and the
    game's state changed.
  - The front-end nudge removed: T fails, with the attract movie behind the menu.
  - Both restored.
- **Lavapipe (Xvfb, 1280x720):** the panel draws in the game's colours: tabs, slanted plates, a cream focus plate with
  dark text, Restart tags, help line, footer prompts in pad letters, then key names once the keyboard is used, and
  the confirm box.
  - Keyboard driving under lavapipe is unreliable on this box (load 50-80, a few frames per second, so presses fall
    between polls). Navigation and capture are therefore tested headless with autoplay.

## The Options row (feature/settings-options-row)
- **Where:** "PC Settings" is the last row of the game's Options (`DG_Options`). The main menu and the pause menu
  both show that one dialog, so one `.gam` patch serves both.
- **How it is built:** `eatlead_quit_data.cpp` `PatchOptions` clones Controller Layout, the only button row.
  - **Behaviour:** the clone keeps the row's look, focus handlers and select sound. Its A handler's 1.9 MB inline
    evaluation (the controller picture) becomes the pause Options row's `ShowDialog(DG_Options)`, 0x1BC bytes.
  - **Handle and counts:** new slot 28 (`0x5177001C`). The slot count goes 28 → 29, `Group_Main` 10 → 11 rows, and
    the instance size +4 KB (0x9384 → 0xA384).
  - **Links:** Controller Layout's next and the scroll list's bottom filler's previous now point at the new row.
  - **Label:** `DG_MainMenu` table entry 14, in 5 languages.
  - **Version:** patch version eatlead-quit-8. The output is byte-identical to the Python reference (7 files, and the
    6 of the no-quit variant), and `quit_outputs.sha256` is updated.
- **At run time:** the menu data records the row's op while it loads. `eatlead_dialog_ops` listeners can now consume
  an op; `eatlead_settings_menu` consumes that ShowDialog and opens the panel, so the game shows nothing and Options
  stays up with the row focused. Quit and the glyphs never consume.
- **`eatlead_quit.menu_items=false`:** the data is still served, with PC Settings only. That is the "-noquit"
  variant, with the front-end map served from the disc. The menu that turns the quit rows off therefore stays
  reachable.
- **Checked:**
  - **Headless:** O (main menu > Options > 8 × Down > A: the panel opens and the op is consumed, B back to Options);
    P (the same from the pause menu in a level); N (quit items off: no quit rows, no patched map, the row still
    opens the panel).
  - **O and P hold A to open the panel and hold B to close it** (review SR1, SR2). They check that the held A isn't
    taken inside the panel and that `eatlead_dialog_ops` logs the consume. After the close they press UP and A: a
    Controller Layout show proves that Options is still up with PC Settings focused. Each of these mutations turns
    O red: the listener not consuming, the hook not skipping a consumed op, no drain after close (B leaks), and no
    nav reset on open (A taken). An unconsumed op re-shows Options and loses the focus.
  - **Lavapipe:** the list scrolls to Gamma / Controller Layout / PC Settings inside the frame, with the game's
    "Adjust / Select" footer. PC Settings takes the bright focus plate, and the panel opens over Options.
- **Retail rows below the new one:** Quit suite C navigated to Controller Layout with 8 × Down, relying on the list
  stopping at the last row. It now uses 7.
- **Title defaults:** `gpu.xenos.precompile_hold_title` (added to `kTitleSettingDefaults` in the PR #16 merge) has
  no row, so the menu neither shows nor resets it.

## The remaining rows (feature/settings-remaining-rows, 2026-12-09)
- **Audit:** a headless boot enumerated the registry (245 settings), compared with the rows' settings.
  - **Already rows, and shown:** fps, window mode, monitor, frame limit, letterbox, resolution scale, anisotropic,
    present effect (bilinear / FSR / CAS), CAS sharpness (with CAS), FSR sharpness and passes (with FSR), FXAA, FOV
    (50-110°), every KBM setting and binding, the skips, both focus settings, quit items, the updater.
  - **Rows hidden on Linux only:** `gpu.d3d12.allow_tearing` and `gpu.d3d12.render_target_path` (and the depth fix
    that depends on the render path) are registered by the D3D12 driver, so they show on Windows only.
  - **Missing:** the port's `eatlead.resume_on_launch`, and these SDK settings a player would want.
- **Added:**

| Row | Setting | Page | Values | Applies |
|-|-|-|-|-|
| Hide the mouse cursor | `ui.cursor_timeout` | Display | Off / 3 s / 10 s | now |
| Vibration | `hid.vibration` | Controls | on / off | now (read on every rumble) |
| Left / Right stick dead zone | `hid.left_stick_deadzone`, `hid.right_stick_deadzone` | Controls | 0-50%, 5% steps (the SDK allows 0-0.99) | now (read on every poll) |
| Controller in the background | `hid.sdl.background_events` | Game | on / off | now; hidden without the SDL input driver |
| Resume on launch | `eatlead.resume_on_launch` | Game | on / off | next start (not in the restart banner: a restart now would resume at once) |

- **Test:** settings suite W. The first boot changes each new row and checks the config file. A second boot on that
  file steps each row again, which shows the value it loaded, and resume logs that it is on ("no save file, staying
  on the menu" rather than "off"). These mutations each turn W red: the resume row removed, the right dead zone row
  pointed at the left setting, no config write on a change, a typo in the vibration row's setting.
- **Next start is not a restart change (review SW1):** `resume_on_launch` is registered restart-required, so the SDK marks
  it restart-pending when the menu turns it on. Before the fix, the banner counted it and X restarted the app, and with a
  save that drops the player straight into the checkpoint. Now `Menu::PendingCount` skips rows tagged Next start.
  - **Why the menu and not the setting:** the row's `Applies` is where the menu says when a change takes effect, so the
    banner counts exactly the rows tagged Restart, whatever their registry mode. Restart-required is still true of
    the setting itself (it is read once at start-up).
  - **Tests:** the logic test turns the resume row on with a restart-mode backend, and expects no pending change and X
    doing nothing. W presses X after the resume row in both boots, and expects no restart. Removing the skip turns
    both red.
- **Vibration off stops a running rumble (review SW2, and SW3):** the SDK zeroes the motors only on the game's next
  rumble call, so the menu sends zero speeds to every user when the row turns off.
  - **Where (SW3):** in the pad filter, on the game's thread, after the SDK's read and outside `g_mutex`.
    - The menu's `Set` only raises a flag.
    - `SetVibration` takes the input system's lock, and a reader holding that lock waits for the UI thread (SDL's
      event pump), so the UI thread must never call it. The first version did: it hung the game for good when the UI
      thread stalled at the moment vibration turned off.
    - Under `g_mutex` it would hang too: the UI thread takes that lock to draw the panel.
    - A Debug build asserts it is not on the UI thread.
  - **Test, settings suite V:** `eatlead_settings_menu.debug_ui_stall_ms=200` posts a 200 ms UI stall that holds
    `g_mutex`, as drawing does, when vibration turns off. V then turns vibration off, on, off. These mutations each hang
    the game on the first press (3 checks red, the pad unread until the run is killed):
    - the stop posted to the UI thread
    - the stop called under `g_mutex`

    No stop at all turns the "motors stopped" check red.
  - **Keyboard and mouse (review SW4):** their commands run on the UI thread, in the panel's Draw, and only raise the
    flag. Enter then Esc in one UI frame closes the panel before user 0's next poll. The pad filter now takes the
    stop before its early return, so it doesn't wait for the next open.
    - **Test, suite K:** `eatlead_settings_menu.debug_ui_commands=8:accept,back` runs both commands together on the
      UI thread 8 s after the open. Draw never runs headless, so this stands in for the keys. The pad first puts
      the cursor on Vibration.
    - K checks that the stop comes after the close. Removing the early stop turns it red (0 stops).
    - **V and K under load (main-verify, 2026-12-09):** V and K failed 3 of 4 merged runs at load ~10. The causes,
      and what is now fixed:
      - **Config state between runs, which explains every one of those failures:** each run toggles vibration and
        saves it. All runs shared one output folder, so V alternated pass and fail, and K failed whenever the
        previous K had passed. V and K now delete their config file first. Without that, the second run in one
        folder fails both.
      - **No real race in the stop itself:** V passed 6 of 6 at load 13-20 on 16 cores, with 2 stops each.
      - **SR3, a real product bug and the remaining source of nondeterminism:** see the next item. It made R come
        up in French, and it could land V or K on the wrong row.
      - **Wall-clock timing in the tests:**
        - K's trigger was "8 s after the open". `debug_ui_commands` now takes `row:commands` and fires when the pad
          has put the cursor on that row.
        - V and K wait for the menu's log lines, not for time. Each step waits only for the last line its press
          logs, because `wait_for` skips everything before its own match.
      - **The checks could be satisfied by autoplay's own echo:** `wait_for 'settings_menu: closed'` is itself a log
        line. That had already weakened O and P's "B closes the panel". `check` and `between` now ignore those
        lines (`game_lines`).
      - **Collisions:** each suite run gets its own output folder (`eatlead-tests/settings-<time>-<pid>`, printed
        first) unless `EATLEAD_TEST_OUT` is set. It is exported, because `run_game.sh` reads it.
  - Headless there is no pad, so the motors themselves are untested.
- **toml++ writes doubles at full precision** (`left_stick_deadzone = 0.10000000000000001`). It reads back exactly,
  so it is only cosmetic.
- **Left out, on purpose:**
  - `gpu.vsync`: it paces the guest's vblanks, so turning it off speeds the game up (see "The verify items, settled").
  - `apu.gain`, `apu.mute`: the game's Options has its four volumes. `apu.force_stereo`, `apu.center`, `apu.lfe`,
    `apu.surround`: surround mix tuning, for few players.
  - `hid.keybind_*`, `hid.mnk_*`: the SDK's generic keyboard pad, replaced by `eatlead_kbm` / `eatlead_keys`. Showing
    both would offer two key maps that fight.
  - `hid.guide_button`, `hid.shared_pads`, `hid.drivers`: no use in a single-player game, or a driver choice.
  - `ui.resolution`, `ui.video_mode_*`, `ui.aspect_ratio`, `gpu.xenos.present_aspect`, the safe area and overscan:
    the video mode the title sees. The game is built for 720p 16:9, and resolution scale is the quality setting.
  - `ui.window_width` / `height`, `ui.min_*`: the window can be resized directly.
  - `ui.bind.*`: the SDK's debug, console and settings overlays.
  - `gpu.xenos.async_shader_compilation`, `async_pipeline_wait_ms`, `store_shaders`, the texture cache limits and the
    other `gpu.xenos.*` accuracy switches: emulation internals, where a wrong value breaks rendering.
  - `eatlead_kbm.prompt_font`: a file path.
  - `app.*`, `title.*`, `kernel.*`, `runtime.*`, `perf.*`, `clock.*`, `log.*`, the `debug_*` settings, `updater.feed_url`,
    `updater.skipped_version` (the update prompt sets it): paths, harness and developer settings.

## Report a problem (feature/report-in-game, 2026-12-11)
- **Where:** the last button before Reset page on the **Updates** page. It opens a dialog over the panel: a kind of
  problem (left/right or A: Crash, Freeze or hang, Graphics glitch, Sound, Controls, Slow or stuttering, Something
  else), a multi-line "What happened?" box, the list of what goes in, and Save report / Cancel. Afterwards it shows
  the file and folder, Open folder and Close, and who to send it to (whoever invited them, or a GitHub issue).
- **Pause:** the dialog lives inside the panel, so the game sees an idle pad the whole time. In a level the panel is
  only reachable from the pause menu (Options), so the game is paused. Focus loss (Open folder brings up Explorer)
  presses nothing when the game is already paused.
- **Not a pause-menu row of its own.** A row in `DG_Pause` means another `.gam` patch: a cloned widget, a new handle
  slot, the slot count and instance size (a dialog that gains a row without more instance size corrupts memory),
  a label in 5 `.loc` files, a new patch version and a new `quit_outputs.sha256`. The report is already three
  presses from the pause menu (Options, PC Settings, Updates page), so it isn't worth that risk now.
- **Typing:** the box takes the keyboard only while it is active (a click, A on it, or at once when the dialog opens
  with the keyboard in use). Then the panel stops forcing `SetNextFrameWantCaptureKeyboard(false)`, the SDK holds
  key downs from the keyboard and mouse layer (`IsOverlayCapturingInput`), and `KeyboardNav` is skipped, so typed
  keys never press buttons. Esc or Tab ends typing and keeps the text (a second Esc, now the menu's own back, leaves
  the dialog). The box is `eatlead_report_box`, handled before ImGui's box sees the key: ImGui takes Esc as "revert",
  which erased the description (review finding 1). Focus from code puts the cursor after the text instead of selecting
  it all. Leaving the dialog keeps the kind and the text for its next open; only a saved report clears them.
  `report_box_test` drives the box with real ImGui, headless. A pad can pick a kind and leave the box empty;
  A on the box starts text input (`SDL_StartTextInput` through the SDK), which shows an on-screen keyboard where the
  system offers one (Steam Deck; unchecked).
- **Writing:** the model returns `kSaveReport`; the SDK side starts a detached thread that owns its job jointly with
  `g_report_job`, and the pad filter or the panel collects the outcome (headless has no panel). Each save has a
  serial: an outcome lands only in the dialog that asked for it, still waiting. B closes the dialog at any time,
  so a write that hangs (an offline OneDrive Desktop) never traps the player.
- **The report:** `main.cpp` connects `settings_menu::SetReportHooks` to `launcher::WriteProblemReportFromGame`, which
  builds the same `ReportContext` as the setup screens' link, logs a line, calls `rex::log::Flush()` (so this run's
  log is complete up to the save) and writes with `WriteProblemReportToFirst`: the Desktop, else `reports` next to the
  logs folder. `report.cpp` never throws (a failure is an error) and removes a half-written zip.
- **The description is not scrubbed.** It goes into `what-happened.txt` byte for byte, and `system.txt` only points at
  it. The tester wrote every word and sees what the report holds; scrubbing is a case-insensitive substring replace,
  so a short user name ("dan") would also rewrite ordinary words ("dangerous"). The dialog says the user name, PC
  name and home folder are removed from everything but what they type. The typed text is never logged (its length
  is) and never sent anywhere: the report is a file.
- **After the review** (notes/review-report-in-game.md): only `*.log` files come from the logs folder (now tested,
  with times set so a tie can't hide an icon); two reports in one second get their own names (the name is taken by an
  exclusive create, `-2`, `-3` after it); COM is initialised for Open folder; the setup screens' report flushes the
  log too. Left as noted: a closed and reopened dialog can start another save while an earlier one is still blocked
  (finding 4), and the setup screens still write on the UI thread.
- **Tests:** `report_box_test` (Esc and Tab keep the text, focus appends); `settings_menu_logic_test` (the dialog's states, focus, serials, texts, strings); launcher
  `test_playtest` (`what-happened.txt` as typed, no file without a description, the given log folder, the fallback,
  both folders failing); `settings_menu_suite.sh` E (pad through the dialog, the zip's description, this run's log
  flushed into it, the rest scrubbed, B twice) and F (a Desktop blocked by a file: saved in the fallback folder).

## Open
- A D3D12 look at the panel and at the Options row on the PC (the session was locked at every attempt).
- Translations: a native speaker's check.
- **Repeat under a stall (review SR3), fixed on fix/vibration-stop-kbm:** the direction repeat counted wall-clock
  hold time. A press held across a frame hitch (autoplay holds 0.15 s, but a stalled game polls later) repeated, and
  the cursor moved twice. `PadNav` now counts at most 0.25 s of any gap between polls (`kMaxPollGap`).
  - **Why 0.25 s:** it is under the 0.4 s repeat delay, so no single stall repeats. An autoplay press (0.15 s and two
    reads) can't reach the delay either. It is above a 4 fps frame, so the delay stays 0.4 s down to 4 fps. The
    first version capped at 0.1 s, which below 10 fps made the delay 4 reads.
  - **Logic test:** at 60 Hz, a 1 s stall with the direction held does not repeat. At 5 fps, the repeat comes on the
    second read.
  - **Mutations:** removing the adjustment turns 2 checks red. Going back to 0.1 s turns 2 red, including the 5 fps
    one.
- **Every settings suite run that changes a saved setting deletes its config file first** (A, I, R, L, C, W, V, K;
  review SR4). Before, I, L and C kept their file between runs. Their checks accept either starting value, so this
  never failed, but a later run could start from a changed setting.
