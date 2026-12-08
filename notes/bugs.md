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

## Abort at exit on Vulkan once stored pipelines are created, since PR #16 (I1, 2026-12-08)
- **Reported** in the integration review (notes/review-precompile.md, I1) as "an abort at exit on Vulkan whenever the precompile hold
  creates pipelines". **Bisected since: the hold and the precompile SDK aren't the trigger. PR #16 (PC Settings menu, 4cdc16f) is.**
- **Symptom:** a Vulkan start that creates the stored pipeline list (any cache with a `.xpso`) aborts when the game exits.
  - The message is `double free or corruption (!prev)`: SIGABRT on the main thread during teardown, in `librexgpu-xenos-vulkan` →
    the Vulkan driver's `free`, exit 134.
  - It happens with a quit through the game (`eatlead_quit.debug_quit_after_s`) and with SIGINT alike.
  - It happens on RADV (the box's AMD GPU) and on lavapipe.
- **Measurements:** Linux, Vulkan, 51-pipeline list seeded, SIGINT at 15 s or a quit 5 s after the menu, real exit codes.

  | Build | Hold | Result |
  |-|-|-|
  | old port + SDK 65a50da (before precompile) | none | 0 (3/3), 51 created |
  | port e225e7d + SDK 202ead1 | on / off | 0 / 0 (2/2 each) |
  | port e225e7d + SDK 306e250 libraries | on | 0 (2/2) |
  | integrate/sdk-pin-2 16bb9ff + SDK f0c1a4a | on | 0 |
  | main 5fc6aa7 (after the integration and PR #4) | on | 0 (2/2) |
  | main 6e59f2e (+ PR #19) | on | 0 (2/2) |
  | **main 4cdc16f (+ PR #16, PC Settings menu)** | on / off | **134 (2/2) / 134** |
  | 4cdc16f, `gpu.xenos.store_shaders=false` | on | 0 (2/2) |
  | main 2ee3fc0 exe + SDK 202ead1 libraries | off | 134 (2/2), the reviewer's swap |

- **So:**
  - Making `precompile_hold_title` default to on only with D3D12 does **not** avoid it: hold off still aborts.
  - The headless suites run `gpu.driver=null`, so they never create Vulkan pipelines and don't hit it.
  - Linux players with a warm cache do, on every exit.
  - D3D12 is unaffected as far as measured (Windows runs of the integration build exit 0, but none with PR #16 yet).
- **Leads:**
  - PR #16 adds an ImGui font at `settings_menu::InitUi` (`AddFontFromFileTTF`), and panel drawing through the overlay.
  - The double free is in the Vulkan backend's teardown, so suspect a UI/immediate-drawer resource (the font atlas texture, or a
    descriptor or pipeline the overlay owns) destroyed twice, or after its device. That would also explain why it needs Vulkan work at
    startup to show.
  - **Next:** reproduce under ASan, or with `MALLOC_CHECK_=3` and gdb (`handle SIGSEGV nostop pass` is needed, the recompiled guest
    uses SIGSEGV), at 4cdc16f vs 6e59f2e. Then check whether a D3D12 warm start with PR #16 exits 0.
- An unpushed, parked change makes the hold D3D12-only, with a test (local branch `wip/hold-d3d12-only` in the hold-default worktree).
  It isn't needed for this bug.
