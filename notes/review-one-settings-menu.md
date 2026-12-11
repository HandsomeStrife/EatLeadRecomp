# Review: PR #43, one settings menu (feat/one-settings-menu 469ea8b, 2026-12-11)

Independent review. Read-only on the branch; worktree `/srv/apps/matt-hazard-wt/rv-onemenu`. Linux headless only (Dan's PC
not used). Every game run was taken one at a time under `flock /tmp/eatlead-game.lock` (the server was overloaded);
builds at -j2.

**Verdict: not yet.** One real defect (R1), and the branch no longer merges with main (R2). The rest is sound: the
intercept, the read override, the gamma override and the audio rerun hold up in reading and in the runs below.

## Findings

### R1 (medium): Controller layout leaves the player on the game's live Options screen, whose changes are thrown away but saved to Profile1
- The walk opens the game's own `DG_Options` once (let through) and goes on to `DG_ControllerLayout`. The first B
  returns to that `DG_Options`: the real screen, fully interactive. The help text says "Back returns to the menu"; it
  takes two Backs, and the first lands on the game's sliders.
- On that screen the read override and the gamma setter override are both on (the trap section 5 of the plan names):
  the sliders start from our values, the Gamma slider's live preview is overridden back to ours (does nothing), and a
  change is never read back (every read returns our setting).
- But B after a change asks "accept these changes?", and **YES runs the game's profile save (op 14): `Profile1` is
  rewritten**, holding our values plus the change, while PC Settings keeps the old value.
- Reproduced (extra runs ZY/ZY2, scripts below): walk to the layout, B, Up x4 to Music, Left x4, B, A (YES) -> 
  `DG_YesNo`, then `DG_MemCardWait` and `save op ... op 14`; `ZY.toml` still `music_volume = 0.75`; the next boot's profile
  dump says `music 0.55`. The player heard no change, and the save they never meant to touch was rewritten.
- This contradicts the PR's headline promise ("The save's profile (`Profile1`) is never written") in the PR body,
  PLAYTEST.md and the help text. It is the game writing, not the port, but the port walked the player there.
- Not destructive (the profile stays valid, the game wrote it itself), but confusing and a broken promise.
- **Fix, author's choice:**
  - (a) Finish the walk on the way back: after `DG_ControllerLayout` closes, press B once more on the let-through
    `DG_Options` (nothing changed there, so it closes at once without the YES/NO). Returning from the layout does not
    show `DG_Options` again (no `Show( DG_Options` in the log), so it needs a "layout closed" signal; the glyph feature
    already watches that screen.
  - (b) Swallow every button except B while the let-through `DG_Options` is up.
  - Either way, add a suite check: after the layout, B, any slider press, B -> no `DG_YesNo`, no op 14. Also fix the
    help text "Back returns to the menu".

### R2 (blocking, author): conflicts with main
`git merge origin/main` (main 2b13a5a, PRs #40 and #41) conflicts in 7 files: `PLAYTEST.md`, `README.md`,
`eatlead_settings_menu.cpp` (the `Apply` switch: kControllerLayout vs the report effects), `eatlead_settings_menu.h`
(SaveSettings vs ReportHooks), `eatlead_settings_menu_logic.h` (the `Action` and `Effect` enums), `settings_menu_logic_test.cpp`
(TestGameOptionRows vs TestReport), `settings_menu_suite.sh`. All are "both sides added" and mechanical to resolve,
but the new Audio page shifts page indices and #41 added a row on the Updates page, so suite runs that count pages and
rows (A, W, V, K, and the report runs) must be rerun after the resolve. The author should rebase, rerun the unit tests and
the whole settings suite, and get a short re-review of the resolution.

### R3 (low): the carry-over assumes the profile is in memory at the first world tick after op 3
The profile I/O runs on the game's background save worker (notes/savestate.md). Headless, op 3 had always filled the
profile by the next tick (H1 carries 0.85 / 0.55, ZY2 0.55). If on a slow Windows disk it ever had not, the carry-over
would copy the defaults and set `carried_over` for good. Notes item 5 (upgrade over the playtest build) is the check
for this; do it with a profile whose values are not the defaults, and look for the `carried over from the profile`
line's values.

### R4 (low, listen on Windows): a volume change applied during a cutscene resets cinematic ducking
The pending rerun runs inside the next script function call, which can be in a cinematic (pause in a cutscene, change
a volume, resume). `AudioSetupFromProfile` sets every bus of the four groups, which may undo the cinematic's ducking of
effects and music until the game's own next setup. Add "change a volume from the pause menu during a cutscene" to the
Windows listen list.

### Not a finding: `sdk_version_check_test.sh` failed once in `run_unit_tests.sh`
The test writes to the shared `/tmp/eatlead-tests/sdk-version`, and another worker was running it at the same time
(`cmake/EatleadTomlCheck.cmake` vanished under it). Alone, with its own `EATLEAD_TEST_OUT`, it passed 16/16. Not this
PR, but every worker sharing that default folder will keep tripping over it.

## What was checked and holds

1. **Profile1 is never written by the port.** No store into profile memory anywhere in the diff; the only guest stores
   are the two gamma stores, our own 4 KiB block, and pad presses. The override is on the read function only, filtered
   by group handle and to indices 0-5, 9. The serializer does not go through the read function (the authors' created
   profile holds 0.75 with our music 0.2; ZY's first op 14 also saved defaults). The only path to a profile write is
   the game's own YES, which is R1.
2. **The intercept.** It consumes `ShowDialog(DG_Options)` by its text in the listener that already consumes the PC
   Settings row's op; no menu data is patched, so the pause-menu corruption class (dialog instance growth) does not
   apply. Every show op is now printed by its ToString, but `eatlead_glyphs` already does that for every show op in
   release builds.
   - Extra run ZP, level 1: pause, Options, PC Settings, Controller layout, B, B back on the pause menu, START resumes.
     START pauses again (a fresh `DG_Pause`), Options opens PC Settings again, B closes it, START resumes into gameplay
     (`DG_BackgroundSave`, `DG_Tutorial`). No desync, no crash.
3. **The press-walk fails safe.**
   - Its only blind press is the first A, on the row that opened the panel. The panel's input isolation and the attract
     suppression (suite T) keep that row focused.
   - The Downs are only sent after `DG_Options` has shown, and any other dialog, a player press or 5 s ends the walk
     with nothing more pressed.
   - `DG_Options` has no destructive row: 7 settings, Controller Layout, our PC Settings.
     - A lost Down puts A on Gamma (a slider: nothing).
     - An extra Down puts A on PC Settings (consumed: opens the panel; the walk then times out).
     - A on Invert would only stage a change, which still needs a YES.
   - Extra run Z: the walk twice in one session. `DG_Options` opens on its first row each time, so it does not remember
     the last row and the seven Downs stay right. Both walks reached the layout screen.
   - ZP: the walk from the pause menu too.
4. **Migration.** The carry-over runs once, copies only settings still at the default layer, sanitizes, and the
   invert rule is the documented OR. `eatlead_game.*` are not in `kTitleSettingDefaults`, so the default-layer test is
   right. A new player's created profile (op 14) carries the defaults, which are harmless. R3 is the one timing
   assumption.
5. **Brightness and volumes.**
   - Gamma: two stores plus the setter override. It is restored from the profile once when switching to the fallback.
   - The audio rerun:
     - Execute was read in the recompiled code: it uses +0x0C (handle, looked up each time), +0x10 (args) and +0x18
       (low bit: unlinked). It never reads the copied +0x04, so the copy cannot follow freed map data.
     - It saves and restores the script context's byte +24 around the call.
     - Our call runs with the caller's context saved and restored, behind a re-entry flag.
   - No crash or hitch in any run. R4 is the only gameplay effect found.

## Runs (Linux headless, Release build of 469ea8b)
- Unit tests: all pass (sdk_version_check: see above).
- Extra runs (scripts in the reviewer's scratchpad, not committed): Z (walk twice), ZP (pause walk, resume/repause),
  ZY + ZY2 (R1): all as described.
- `settings_menu_suite.sh` (all 17 runs): 151 checks, 0 failures.
- `quit_suite.sh` 59 checks, `prompts_suite.sh` 42, `flow_suite.sh` 27, `skips_suite.sh` 31, `slots_suite.sh` 53 (seeded
  from this build's flow G save, map 342be9db1b25fc10): all pass.
- **Mutations of my own** (guards not in the author's table; each rebuilt, run, restored, rebuilt clean):
  | Guard broken | Run | Result |
  |-|-|-|
  | No drain when the Controller layout row closes the panel | settings Y | caught (2 failures: the held A reopened the panel; the script failed) |
  | No re-entry guard on our audio setup call (`g_in_audio_setup` in `RunPendingAudioSetup`) | settings G | caught (14 failures, the game crashed) |
- Not run: the merge with main (R2 needs the author), anything on Windows.

## Before merging
1. Fix R1, with a suite check for it, and correct the Controller layout help text in all five languages.
2. Rebase on main (R2), rerun the unit tests and all suites listed above, and have the fix and the resolve re-reviewed.
3. The Windows list in notes/options-merge.md, with R3 (upgrade over a profile that has non-default values) and R4 (a
   volume change during a cutscene) added.
