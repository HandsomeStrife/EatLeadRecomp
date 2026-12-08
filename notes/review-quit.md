# Review: PR #4, feature/quit at 66db51a (2026-12-08)

**Scope:**
- `eatlead_quit_data.*`: builds the patched menu, game and string data
- `eatlead_quit.cpp`: serves that data, recognises our objects, the YES/NO listener and the exit guard
- `eatlead_dialog_ops.*`: one hook with listeners
- the glyphs listener change in `eatlead_glyphs.cpp`
- `notes/menu-quit.md` section 7

**Method:**
- Read every changed line.
- Read RequestExit (`sub_82093630`) in the generated code.
- Built 66db51a in my scratch clone (submodule SDK, -j4).
- Ran headless checks, null GPU: generating the data and comparing it byte for byte with the author's Python reference, the debug quit, the
  debug relaunch, the Controller Layout route, a guard mutation, and start-up timing.
- The build, generated code, patched data and logs were deleted afterwards. No worktree touched, Dan's PC not touched.

## What I checked and found sound

### The quit-vs-restart guard in OnTitleExit
- `ShouldCloseOnTitleExit` closes the app only on `kNormalExit` **and** after our YES (`g_quit_requested`) **and** when the game really
  asked for the dashboard (`XLNI_DASH_ARCADE` seen in the launch hook). Anything else keeps the stock Restart/Exit prompt.
- `OnTitleExit` still calls `autoplay::Stop()` first.
- **Results:**

| Run | Result |
|-|-|
| Q: `debug_quit_after_s=5` | "requested true, to_dashboard true -> close the app", exit 0 |
| R: `debug_relaunch_after_s=5` | "quit_requested false to_dashboard false -> stock prompt". The app stays open until SIGINT (124) |
| R with the guard reduced to `reason == kNormalExit` | exit 0: the app closes on a relaunch. The guard does real work |

### The served data: byte-identical to the Python reference
- I generated the patch with this build into an empty cache, and ran the author's `final2.py` against the same disc. I read it first: it
  only reads the disc and writes to its output folder.
- **All 7 files are byte-identical:** the front-end `.map`, the `.gam`, and the five `.loc` files.
- The C++ checks every byte it touches against the retail bytes, with unique matches. On any mismatch it serves nothing, and the menus stay
  retail ("menu items disabled", logged).
- The disc is never written. The copies live under `<cache_root>/eatlead_patch/eatlead-quit-7/`, so an uninstall deleting `cache\`
  (PR #12, W9) just means they're rebuilt at the next start.
- **Caveat:** the reference comes from the same author, so it proves the C++ matches their own understanding of the format, not the format
  itself. The Windows and Linux runs on real menus cover the rest.

### The row depth fix
- The served `.map` has Select Map at -3, Credits at -2 and Quit Game at -1, so every gap is at least 1, as in retail. That matches the
  reference, and the author's Windows screenshots of the focused and unfocused plates.

### The listener split
- `dialog_ops` owns the only hooks on `0x82259630` and `0x82259258`. Listeners run before the op, in the order they were added:
  `glyphs::OnTitleLaunch` adds first, then `quit::OnTitleLaunch`. Both are added before any game thread runs.
- **The order is safe both ways:**
  - `Notify` reads `op` from `r3` once, before any listener.
  - The glyphs listener (`PrintOp`) calls a guest function but saves and restores the whole `ctx`.
  - The quit listener's `QuitGame` calls RequestExit, a leaf that only stores a flag through r10 and r11 and leaves `r3` alone. So the real
    hide op still gets its own object (see Q3).
- **Glyphs' behaviour is unchanged:** the listener body is the removed hooks' body.
  - At runtime on this build, every show and hide op is seen through the listener.
  - The author's route (level 1, pause, Options, 9th item) logs `Show( DG_ControllerLayout` as the layout.
  - The "Controller Layout left" line doesn't show in this route, because the debug `pad_script` injects after the pad filter chain, so B
    never reaches `LayoutPadFilter`. The author's run behaves the same, so this is a test-route limit, not a regression.

## Findings

**Q1. Medium (tests): none of this is in a committed test.**
- The notes cite a "Quit suite (6 runs)" and two mutations (guard removed; any YES quits). They live only in the author's scratchpad:
  `port/tests/headless/` on this branch has autoplay, flow and skips only.
- So a later change to the guard, to the YES recognition, or to the listener order would pass every suite. I showed the guard mutation
  changes behaviour, but nothing in the repo would notice it.
- **Fix:** commit a `quit_suite.sh` with:
  - the debug quit (exit 0)
  - the debug relaunch (still running at SIGINT)
  - main menu YES / NO / B
  - pause Quit to Desktop YES / NO
  - native pause Quit YES (back to the menu, no quit)
  - a Controller Layout show
- Also commit the Python reference, or better, a stored hash of each of the 7 outputs: hashes can be committed without shipping game data.
  Check them in the suite.

**Q2. Merge order: PR #10 (kbm-prompts) still has the old hooks.**
- PR #10's `eatlead_glyphs.cpp` defines `REX_HOOK_RAW(sub_82259630)` and `REX_HOOK_RAW(sub_82259258)`.
- Whichever of #4 and #10 merges second must move glyphs onto `dialog_ops::AddListener`. Otherwise the duplicate symbol breaks the link,
  or a merge resolution that keeps both breaks it.
- Rerun the Controller Layout route afterwards.

**Q3. Low: `QuitGame` calls a guest function with the hook's live `ctx`, and doesn't restore it.**
- It's safe only because RequestExit is a leaf that touches r10 and r11. If the address ever changed to a non-leaf, it would corrupt `r3`
  (and the CR and CTR registers) for the hide op that runs straight after.
- **Fix:** do what `PrintOp` does: `const PPCContext saved = ctx; ...; ctx = saved;`. Or set the exit flag after the op, from a post-op
  listener.

**Q4. Low: every start reads and patches about 107 MB.**
- `Build` reads all 7 source files (38 MB map, 69 MB gam, five `.loc` files) and patches them in memory on **every** launch. The stamp
  only skips the write.
- Measured here: about 0.9 s per launch at load average 40, cold or warm. Earlier runs under heavier load took 3.1-3.5 s.
- Also, the stamp covers only the version and the source sizes. A disc with the same sizes but different bytes outside the patched spots
  would be served the old copy.
- **Fix:** stamp a hash of each source file, or of each output. With a matching stamp and the outputs present, skip the reads, or check
  only the touched regions.

**Q5. Info:**
- `AddListener` silently drops listeners after 8, and isn't thread-safe once the game runs. Both are documented, and two are used.
- German uses "Spiel beenden" for both Quit Game and Quit to Desktop. It's correct, but the two rows read the same. Worth a look by a
  German speaker.
- The pause confirmation still defaults to NO and the main menu's to YES (an open point in the notes).

## Verdict: PR #4 - **merge after Q1**
- The guard is correct and shown to matter.
- The served data is byte-identical to the reference, checked against retail bytes, and falls back to retail menus.
- The depth fix is in.
- The listener split keeps the Controller Layout detection, and the listener order is safe.
- **Q1:** commit the quit suite and output hashes, so the guard and the YES recognition are protected in the repo.
- **Q2** has to be handled in whichever merge comes second.
- Q3 and Q4 are small.

# Re-review: PR #4, feature/quit at 78b2ca2 (2026-12-08)

**Method:**
- Read `78b2ca2` and the rebase onto `171a63d` (main with PR #10).
- Trial-merged it in my scratch clone onto both origin/main (`eb37bfb`) and local main (`7e2e55f`, with #7, #11, #13 and #15).
- Built 78b2ca2 (-j4) and ran `quit_suite.sh` (all 11 runs) and `prompts_suite.sh` (K R O).
- Everything scratch was deleted afterwards. No worktree touched, Dan's PC not touched.

## It merges cleanly
- **Onto origin/main `eb37bfb`:** clean, 10 files, +1152 -95.
- **Onto local main `7e2e55f`:** clean, the same 10 files.
- Nothing #7, #11, #13 or #15 touched overlaps it.

## Each finding
**Q1: closed.**
- `port/tests/headless/quit_suite.sh` is committed, with D E M N K P Q U C H F. **30/30 PASS** on my build:
  - the debug quit exits 0, and the relaunch keeps the stock prompt (124)
  - main menu YES / NO / B
  - pause YES / NO
  - the pause menu's own Quit goes back to the menu without quitting
  - the Controller Layout show reaches the glyphs listener
  - the 7 served files match `quit_outputs.sha256` (only hashes are committed, never game data)
  - the second start reuses the files
- The guard (E) and "any YES" (U) are what the earlier mutations broke, so these runs now protect them in the repo.

**Q2: closed.**
- `eatlead_dialog_ops.cpp` holds the only `REX_HOOK_RAW` on `0x82259630` and `0x82259258`. Glyphs and quit each add a listener in
  `OnTitleLaunch`, and the glyphs listener body is the removed hooks' body.
- Run C shows the Controller Layout op reaching glyphs. The prompts suite's switching checks all pass (see Q5 for the script's one red line).

**Q3: closed.** `QuitGame` saves `ctx` before RequestExit and restores it after.

**Q4: closed.**
- The stamp holds each source's size and a hash of 16 × 64 KB blocks (about 7 MB read instead of 107 MB). The stamp file adds the two
  watched object positions and the output sizes.
- Reuse needs the stamp line, nonzero positions, and every output present at its recorded size. A truncated write fails the size check,
  so it's rebuilt.
- Run F shows the second start using "already written", serving the files, and exiting 0.
- **Info:** a reused start no longer re-checks the retail bytes. A player-modified source that keeps its size and all 16 sampled blocks
  would be served the old patched copy. That's an acceptable trade, and still better than the old size-only stamp.

## New
**Q5. Medium (the prompts suite is red on this branch): `prompts.txt` waits in the wrong order.**
- It waits for "button sheet at", *then* for the front-end map load (`wait_for … ce314ea5f3f1f99e\.map`).
- On this build the map line is logged at 05:34:51.178 and the sheet is found at .195 (asset 0111 directly, without the short-lived 00A2
  object first). The second `wait_for` only counts lines after the first one ended, so it times out after 60 s.
- K and R then report "the script ran without failures (matches=0)". All the other prompts checks pass (11/13): the switches, the
  rebinding and `prompt_icons=false`.
- The script's own comment ("The sheet is found before the front end map loads") no longer holds after the rebase.
- **Fix:** wait for the map first, then for the sheet, or wait for either with one regex. Then rerun K and R.

## Verdict: PR #4 at 78b2ca2 - **merge after Q5**
- Q1-Q4 are closed, the quit suite is 30/30, and the branch merges cleanly onto both origin/main and the main about to be pushed.
- Q5 is a two-line script fix, but as it stands the prompts suite (K, R) fails on this branch.
