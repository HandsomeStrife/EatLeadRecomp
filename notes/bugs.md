# Known issues (from play-testing)

## 2026-12-07: first Windows play-test (D3D12, RTX 4070 SUPER, 30fps build)
- WORKING: controller input, sound and music, cutscenes/FMV, title screen and progression into gameplay.
- FIXED (config): crate/TOFU label flicker. gpu.d3d12.render_target_path=rov fixes it (Run A, Dan confirmed). Proper RTV fix: backport Xenia canary #1131.
  Likely in the Xenia-derived GPU path (render-target/EDRAM or texture cache), not game code.
  Next: get the location plus a screenshot or clip from Dan, compare against the Vulkan driver, then try the gpu.* render-target settings.
- Flicker detail (Dan): crate label/decal textures on the first level appear and disappear.
  Recording: Win+Alt+R capture on Dan's PC (probably %USERPROFILE%\Videos\Captures).
  The pattern suggests decals: depth bias / polygon offset or depth-format precision in the D3D12 path.
- MISSING: no way to quit the game. The 360 original had no quit option; add "Quit" to the menus.

## Requests
- HD/4K quality pass: internal resolution scaling, texture quality/replacement, filtering, AA and other improvements. Needs a plan first.
- KBM mode requested (raw mouse aim, rebinding, KB glyphs). Design in notes/kbm.md (matt-hazard-kbm).
- QoL features requested: list to be agreed with Dan.
- Dan couldn't skip the in-engine Sonny Tang cutscene: find the skip button and gating, and make skipping always available (QoL).
- First-run pop-in: lazy pipeline compilation (744 pipelines). Fix: precompile in the install wizard / at boot from a shipped pipeline list (matt-hazard-installer).
- Jagged edges at 1x (no AA): test resolution scale 2x (SSAA). Screenshot notes/screens/aniso16-jaggies.png (local only).
- aniso 16x + ROV: Dan confirms textures look much better, no flicker.
- KBM raw mouse aim: accepted by Dan (2026-12-07). Fixed: pitch-limiter false ceiling (a guard worse than the hole), and zoom-transition easing eating mouse deltas.
- Depth-bias A/B (2026-12-07): RTV + shader offset fixes the TOFU labels at 1x and 2x; startup pipelines 3573 in 0.3 s (1x) / 1.0 s (2x) vs ROV 836 in 56 s. Shipping default: RTV + fix.
- Hard self-shadow line on objects (e.g. the tub lids): present on ROV 1x and 2x too, so pre-existing (original look or shared emulation inaccuracy). Backlog: shadow shader replacement.
- Follow-ups from the flow re-review (merged PR #6): G1 confirm the focus pause never fires on the death or level-end screens (die in level 1 with the game-state log on, alt-tab, check the gameplay camera writes 0/s); G2 the confined load-wait scan could in principle miss the value on some maps (falls back to the normal 2 s wait, logged).
- Installer follow-ups (PR #2 merged): on Dan's PC, run a full GUI uninstall with its prompts after a reboot; make a refused game-file deletion visible to the player (done on fix/uninstall-refused-visible: exit codes from `--delete-game-files`, and a message in the uninstaller). Before the first signed release: generate the release signing key on Dan's PC (never in the repo).

## Flaky under load: skips run D (2026-12-08)
- On merged main a5bf4eb, at load average ~47, run D failed twice: "START alone pauses and does not skip (skips=1)" and "the skippable gate stays shut until Y (forced on 3 log lines)".
- Rerun alone at the same commit: 7/7 pass.
- To check: is this only the pad script's timing (START held into the Y window), or can a slow frame on a real PC make START skip a cutscene? Reproduce under CPU load (e.g. stress-ng), then fix the test or the gate.
- **Result (fix/skip-gate-under-load): the test, not the gate.** Two harness faults:
  - **The check windows were keyed on the clock.** "START alone" counted skips between the first `pad_script t=3x.xs press 0010` line and the first `t=3x.xs press 8000` line, and "gate stays shut" counted `skip_trigger [1-9]` from "Intro returned" to that same Y line. When the Y press is logged at t >= 40 s, the end pattern never matches and awk reads to the end of the log. The window then holds the legitimate Y skip ("skipping cinematic ... (Y)") and every later hook-count line with `skip_trigger 1`. That is exactly "skips=1" plus "forced on N log lines". Reproduced on main's checks with Y at 41 s: both fail, and the only skip in the log is the Y one, 0.5 s after the Y press. A D run in `/tmp/eatlead-tests` at 03:26 (another worker's local variant, START 28/33/37, Y at 41) shows the same.
  - **The presses were keyed on the clock too.** `pad_script` fires at fixed seconds after the first pad poll. Pad polls stay on time even when the machine is starved; the game does not. With the game and 24 or 48 CPU hogs all at nice 19 (load 43 to 101), the front end came up 15 s late. Every press landed on the wrong screen and 5 of 7 D checks failed (8 runs). At the box's own load of 47 to 57, main's D passed 4/4. Run E had the opposite weakness: its checks were all "lacks", so if a run never reached the cutscene, it passed without testing anything.
- **Why it is not a real race:** CinematicSkip's gates are forced only in `kSkipPending`, which is reached only through `kClosingMenu`, and that only on a Y press while the game is paused. No timing makes START (or a slow frame) take that path. A retail START skip happens only in cutscenes the game marks skippable, which is retail behaviour; it would also be logged "(retail START)", not "(Y)". New unit test `TestSlowFramesNeverSkipWithoutY` covers 54 cases: START held 1, 3 or 12 frames; frames of 16 ms to 1.2 s; world-tick stalls; latched, modal or no pause; plus a second START, A and B, and no Y. The gates are never forced and B is never pressed. Letting START take Y's path turns 26 of the cases red.
- **Fix:**
  - D and E are now autoplay scripts (`port/tests/autoplay/skips_D.txt`, `skips_E.txt`) that wait for each step: the front end map, the new-game map, `playing movie Intro`, `movie Intro returned`, and CinematicSkip being polled. A slow machine only makes them slower, and a step that never comes fails as a named `wait_for` timeout.
  - The windows are bounded by the script's own markers, and `between` now fails when either end is missing instead of reading to EOF.
  - E must reach the cutscene and finish its script.
  - Checked: D and E pass 13/13 at load 50. D with Y 9 s after START passes. D with the gate always forced (`ForceSkip` returning `enabled`) fails 4 checks: "gate stays shut until Y" (4 lines), and the Y steps, because the forced gate skips the cutscene before START is pressed.
- **Second pass (same branch): the flow suite, and what load did to the gate.**
  - The flow suite's level runs (L, O, F, P, T, G) are autoplay scripts too (`port/tests/autoplay/flow_*.txt`). The focus loss, which was a timer from the first frame (`debug_fake_focus_loss_s=36`), is now faked at its point in the script by a new autoplay command, `set <setting> <value>` (here `set eatlead_focus.debug_fake_focus_loss_s 1`). Every run first checks that its script reached every step, so its "lacks" checks cannot pass without testing anything.
  - **The harness, under load:** an autoplay `press` held a button for 0.15 s of wall time. A starved game reads the pad less often than that, so presses were missed. A press and its release now each last at least two reads of the pad by the game. A new command, `press_until <button> <every s> <regex> <timeout>`, repeats a press until the game shows it took it. It is used for START on the title (`game_state: unpaused`), A through the new-game menus (the new-game map loads), A on the Intro movie (`movie Intro returned`) and A on the tutorial popups. These steps used to be fixed waits.
  - **A real gate weakness, in the safe direction:** with the game starved, Y was taken in the pause menu, but the menu took over 2 s of wall time to close ("pause menu did not close, gave up"). In another run the pending skip outlived its 3 s before CinematicSkip's own 1.5 s game-time minimum came round. Either way **the player's Y skip was dropped**. START never skipped. Both timeouts now need their pad-poll count as well as their time (120 and 180 polls, the same as 2 s and 3 s at 60 frames a second). On a normal machine nothing changes; on a slow one they last as long in game time. A request is still given up in game time. The unit test `TestSlowGameKeepsYSkip` (4 frames a second, latched and modal pause) failed before the change and passes after it; ignoring the poll counts makes it fail again. The existing stale-request tests pass unchanged.
  - L's "new-game map loads in under 1.5 s" is a wall-clock measurement of the feature itself (the 2 s minimum load is gone), so it needs an unloaded machine. It is the one check left that a loaded machine can fail.

## Intermittent: prompts suite run R, second switch to the keyboard sheet (2026-12-08)
- On merged main (with PR #4), at load ~14: `prompts.txt` line 21 (`key Up` after the pad, then wait 10 s for "now shows the keyboard and mouse sheet") timed out once. Three reruns passed.
- Possible causes: the key lands while the game's sheet is still being switched back, the 10 s limit, or a real missed switch with rebound keys. To find out: loop run R about 20 times, and log the keyboard-active state on every press.
- **Result (fix/prompts-switch): the game missed the switch, not the test.**
  - On origin/main 8d72438, R failed 5 times in 20 (load 23 to 27), always at line 21.
  - Measured from the switch to the game's sheet (the pad press) to the `marker keyboard again` just before the key: all 5 failures were at 0.177 to 0.210 s, and every run at 0.217 s or more passed.
  - **The cause:** `DeviceSwitch` switched only on the input itself, and only if the other device had been quiet for 250 ms. The pad counts as in use on every read while DOWN is held, so the key came inside the window. It was recorded but never acted on, and with no further key the prompts (and mouse aim) stayed on the pad. A player who taps the pad and then a key within a quarter second sees the same. It also applied the other way round, to a pad tap just after a key. How long the screenshot between the two took decided which side of 250 ms the key landed on.
  - **Fix:** the input inside the window is remembered, and `DeviceSwitch::Settle(now)`, called every frame and on every prompt check, switches once the other device has been quiet for 250 ms. A device that keeps reporting (a held stick, held keys) still keeps the game.
  - **Tests:** `kbm_logic_test` covers a key 100 ms after the pad (no switch at 100 ms, a switch at 250 ms), a pad press 200 ms after a key, and a key tapped while the pad is held (never switches). Against the old `DeviceSwitch` two of these fail. `prompts.txt` gains a step that always hits the window: a pad press, then a key at once, with nothing in between. On the old build it failed 3 of 3 runs.
  - **With the fix:** K passed, then R 20 of 20 (load 30 to 39, higher than the failing runs), then O passed. In the new step the keyboard sheet comes back 0.28 to 0.36 s after the pad press, which is the pad press plus the 250 ms window: the deferred switch at work.

## Fixed: abort on Vulkan once the "Optimising shaders" runtime writes warm.toml (I1, 2026-12-08)
- **Symptom:** on main from PR #16, every Linux Vulkan launch aborted (exit 134) once the stored pipeline list had been created,
  cold starts included. On Windows D3D12 the same moment logged `SIGABRT`, and closing the window then ended in `0xC0000409` with an
  Application Error event and a crash dump.
- **Cause:** a toml++ configuration mismatch, not a Vulkan or SDK bug, and not the precompile hold.
  - PR #16's `eatlead_settings_menu.cpp` included toml++ with exceptions on, while every launcher file uses `TOML_EXCEPTIONS 0`.
  - toml++ is header only, so the linker kept one copy of each inline function, built for one mode or the other.
  - When the runtime's watcher wrote `warm.toml` (`WarmStamp::Save`), toml++'s formatter read a garbage length and asked the SDK's
    allocator for 2^63 bytes. It threw, and the throw on that thread ended in `std::terminate`.
  - Bisected first to 4cdc16f, then traced under gdb.
- **Fix (fix/settings-exit-double-free):**
  - `TOML_EXCEPTIONS=0` is a compile definition of every target that gets the toml++ headers.
  - The settings menu reads its config back with the no-exceptions `parse_result`.
- **Tests:**
  - The review found the first static check missed five ways of adding a toml++ file in another mode (notes/review-settings.md,
    TC1). Now (fix/toml-binary-check):
    - every file includes toml++ through `port/thirdparty/tomlplusplus/eatlead_toml.h`, which doesn't compile without
      `TOML_EXCEPTIONS=0`
    - `port/tests/toml_config_test.sh` forbids any other include of `toml.hpp` and any other toml++ setting, in a file or in CMake
    - on Linux every build ends with `port/tests/toml_binary_check.sh`: no linked binary may hold toml++ built with exceptions
      (`toml::vN::ex::` symbols)
  - `port/tests/headless/vulkan_exit_suite.sh` boots twice on Vulkan and requires exit 0. It fails 6/6 at 4cdc16f and passes after
    the fix, on a GPU (RADV). On lavapipe it still sees LP1 (below), a different abort.

## Open: lavapipe only, abort in the game's teardown after the quit (LP1, 2026-12-08)
- **Symptom:** with only Mesa's lavapipe as the Vulkan device (`VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.x86_64.json`),
  the game exits 134 (SIGABRT) after `eatlead_quit: quit to desktop requested`. glibc reports heap corruption, worded differently
  from run to run: `double free or corruption (out)` or `(!prev)`, `corrupted size vs. prev_size while consolidating`.
  - Cold and warm caches alike (suite runs R and W), so it isn't the stored pipeline list.
  - Not every time: 9 of 10 boots of the fixed build (5 suite runs, 2026-12-08), and 3 of 3 for the reviewer.
  - RADV on the same build and the Windows D3D12 build exit 0.
- **Not I1:** the reviewer saw it at 16bb9ff, before the settings menu existed and with every toml++ user already in one mode.
  The fixed build has one toml++ mode and still aborts.
- **Where:** the crash stack runs through the SDK's Vulkan backend tearing down (`librexgpu-xenos-vulkan.so`), into `free()`,
  in some runs from inside `libvulkan_lvp.so`. The SDK's exported symbols are too sparse to name the function.
- **Next:** ASan (or a Debug SDK) on lavapipe, to find the first bad free. It probably belongs in the SDK, upstream after Dan's yes.
- **In the tests:** `vulkan_exit_suite.sh` prints the device, and reports this abort as `KNOWN` instead of failing, only when
  every part of the description above matches.

## Flaky once: quit suite run K (2026-12-08)
- On the #22 build, "main menu B keeps running" exited 5 instead of timing out (124), once, at load ~9. The same binary passed 30/30 earlier, and the #25 build passed 3/3 straight after. Not investigated; record any repeat here.
