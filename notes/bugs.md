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
