# Review: PR #10, feature/kbm-prompts at d3a8037 (2026-12-08)

**Scope:** the one commit on top of feature/kbm 1156adc:
- `eatlead_glyphs.cpp`: locating the sheet, the fetch-constant switch, building and uploading
- `eatlead_glyph_sheet.*`: the 512 sheet, `HiResFetch`, `IsGameSheetFetch`, `ClassifyHeader`
- the tests, `prompts_suite.sh` and `THIRD_PARTY.md`

**Method:**
- Read every changed line, and checked the fetch-constant fields against Xenia's `xe_gpu_texture_fetch_t`.
- Traced the game's physical-memory frees in the generated code (read-only).
- Built d3a8037 in my scratch clone (-j4).
- Ran the unit tests, 9 guard mutations, `prompts_suite.sh` (K R O), and three extra headless runs with KBM forced on from boot. Two of them
  used a scratch-only probe: every second, it compares our texture memory against what we last wrote.
- The build, generated code, probe and logs were deleted afterwards. No worktree touched, Dan's PC not touched.

## What I checked and found sound

### The header guard: exact match only, and it holds
- `ClassifyHeader` reports:
  - `kGame` only when the six words equal the game's captured words, and those are a valid 256x256 tiled 8:8:8:8 sheet fetch
  - `kOurs` only when they equal `HiResFetch(game, our base)`, and that isn't empty
  - anything else as `kOther`
- `Apply` returns on `kOther` before it writes. Even without that early return, it writes our words only over `kGame` and the game's words
  only over `kOurs`.
- The object is found by its exact inline name `ui_x360buttons`, through the game's asset table.
- **Mutations G1-G3** (no exact match, an empty "ours" accepted, no validity check on the game's words) are all killed.

### The fetch constant: right field for field
- The fields match Xenia's layout:
  - pitch: dword 0 bits 22-30
  - base: dword 1 bits 12-31
  - size: dword 2, 13 + 13 bits
  - `mip_max_level`: dword 4 bits 6-9
  - `packed_mips`: dword 5 bit 11
  - mip address: dword 5 bits 12-31
- The format, endian, swizzle, filters and clamps are kept.
- The 512 mip chain fits: 256/128/64/32 at +0/+0x40000/+0x50000/+0x54000, each level 4 KB-aligned, with no packed tail.
- Our base is in the 0xA0000000 view, which has no host offset, so `& 0x1FFFFFFF` is the physical address the GPU reads.
- **Mutations G6-G9** (packed_mips left on, max level kept, pitch kept, endian field cleared) are all killed.

### Freed or overwritten memory: no path found, and tested at runtime
- **Our texture is allocated once and never freed**, so a fetch constant holding our words can never point at freed memory.
- **The game's texture is never written.** Only the six words in the asset object change.
- **A stale header location:**
  - Every write is preceded by a fresh read and classification, so a moved, freed or reused object gives `kOther`, and the location is
    dropped without a write.
  - The one theoretical gap is freed memory that still holds exactly our 24 bytes, being switched back to the pad. Then the game's words
    are written into a dead block. That needs an exact 24-byte coincidence.
- **The reverse direction: could the game free *our* memory through words we planted?** This is what makes unloading an object that holds
  our words dangerous.
  - **Statically:** in the game's code, the only path to `MmFreePhysicalMemory` is `sub_82104DD8 → sub_820AE520`, which creates and frees a
    temporary 64x64 texture. The other callers are inside the D3D library. No per-asset texture is freed through its fetch constant.
  - **At runtime, the trigger is real:** with KBM forced on from boot, our words are written into the short-lived boot object (asset
    00A2), which the game then discards.
  - **In one run**, the game reused that object's memory while it still held our words. The guard logged "no longer holds the sheet" and
    wrote nothing.
  - **The probe found our texture intact every time:** 59 checks over a minute on the menu, then 86 checks through two level loads
    (`3e7adf58…` and `342be9db…`).
  - The asset-0111 object kept our words across both level loads, without moving.
- **Title exit:** a title launches once per process, and a title exit means an app shutdown. So the globals that are never reset (texture,
  header, original) have no relaunch path.

### Thread safety
- `Tick` (finding the sheet, switching and uploading) runs only on the game thread, from the input tick `sub_821116B0`.
- The build thread only touches host memory, and hands over under `g_build_mutex`.
- The layout-panel flags are atomics, and the op cache is under `g_op_mutex`.
- **The GPU side:** the 24-byte write isn't atomic, so if the game's draw thread copies the constant at that moment, it can read a mix.
  Every possible mix differs only in base, pitch, size, mip address and max level. All of those combinations still point inside guest
  physical memory with a valid format, so the worst case is one frame of a wrong sprite. No crash and no out-of-range read.
- The same applies to rewriting our texture in place after a rebind: one frame can mix the old and new sheets.

### Redraw on rebinding
- `CurrentKbmTexture` compares the built `GlyphSet` with the live one on every tick, and starts one build at a time.
- When the build lands, `Apply` uploads it. When the header already holds ours, it uploads without rewriting the words.
- **Suite run R** (A=G, forward=I) draws the rebound sheet, and its dump differs from the default one.

### The glyph art is original
- Keycaps, mice, arrows and the WASD cluster are drawn by code at run time.
- The fallback is a 5x7 pixel font written in the source.
- No image or font file is in the tree, and none is shipped. Labels use a system font on the player's machine.
- The game's sheet is read from memory at run time for the pad glyphs, and is never stored.
- `THIRD_PARTY.md` lists stb_truetype (MIT/Unlicense) and ImGui (MIT) through the SDK.

### Tests
- Unit tests: all pass, `glyph_sheet_test` with TrueType.
- `prompts_suite.sh`: 13/13 PASS.
  - K: found through the table, allocated once, drawn from the bindings, ours/game's/ours = 2+1 switches, never `kOther`, 512x512 dump.
  - R: rebound.
  - O: `prompt_icons=false` touches nothing.

## Findings

**P1. Low: a level load or reload isn't in the suite.**
- My two probe runs are the only evidence for the discarded-object and level-load paths. The suite stays on the front end.
- **Fix:** add a run that forces KBM from boot and walks into level 1 (the flow suite's `LEVEL` route), with a debug check like my probe
  (`debug_log`: re-read our texture once a second, log if it changed).
- Cheaper hardening for the boot case: switch only after the same header has been seen on two lookups in a row. The 00A2 object lives
  about one second.

**P2. Low: a partly changed header holding our words would never be restored.**
- If anything changed one of our six words in place, the result is `kOther`, and the location is dropped.
- The next lookup can't find it either, because it matches neither a game-sheet fetch nor ours. So the prompts would stay on our sheet
  after switching back to the pad.
- Nothing seen does this.
- **Fix, if wanted:** when an object named `ui_x360buttons` holds a fetch whose base is ours, put the game's words back.

**P3. Low: the detached build thread can outlive shutdown.**
- It writes `g_kbm_texture` and friends under `g_build_mutex` when it finishes. A build still running at exit, for example right after a
  rebind, can race static destruction.
- **Fix:** keep a `std::jthread`, or a shared flag the destructor waits on.

**P4. Low: two sheet-recognition checks survive mutation, and `Apply`'s order is subtle.**
- Removing the tiled-bit check (G4) or the non-zero-base check (G5) from `IsGameSheetFetch` leaves the unit tests green. Add one case each.
- `Apply` relies on `Upload()` running before `state == kGame` in its `&&` chain, so a rebind is uploaded while ours is already showing.
  That's correct, but fragile. A one-line comment, or splitting it in two, would protect it.

**P5. Info:**
- The 2x sharpness is only confirmed on the guest frontbuffer. Looking at the presented frame on an unlocked desktop (as the notes say) is
  still open.
- A torn fetch constant is benign (see "Thread safety").

## Verdict: PR #10 - **merge**
- The guard is exact-match only, and its key mutations are killed.
- The fetch fields are right, and the game's texture is never written.
- No path leaves the game pointing at freed memory: our texture is permanent, and the one real discard of an object holding our words left
  our memory untouched, on boot and through two level loads.
- The art is original, and the suite passes 13/13.
- P1 (put a level load in the suite) is the useful follow-up. P2-P4 are small.

# Review: fix/prompts-switch at 8c2ed6f (2026-12-08)

**Scope:**
- `DeviceSwitch::Settle`: input now records a time and settles. `BuildFrame` and `PromptsWantKbm` call `Settle(NowMs())` under
  `g_switch_mutex`.
- three logic tests
- a "key straight after a pad press" step in `prompts.txt`, with the suite's counts at 3 + 2

**Method:**
- Read the diff and every caller.
- Ran 6 mutations of `kbm_logic_test` on a scratch export.
- Built 8c2ed6f in my scratch clone (-j4) and ran `prompts_suite.sh` twice: **13/13 PASS both times.**
- Everything scratch was deleted afterwards.

## The checks
**No oscillation.**
- A switch goes only *toward the device used most recently* (`last_kbm > last_pad`, or the reverse, strictly), and only once the other
  has been quiet for 250 ms. A tie keeps the current state.
- With both devices in constant use, neither condition holds, so it stays put. To flip back, the other device has to become the most
  recent and then stay quiet itself for 250 ms.

**A held device keeps the prompts.**
- **Keyboard:** held keys call `NoteKbmInput()` on every frame (`BuildFrame`).
- **Pad:** a pad counts as in use on every poll while a button is down, a trigger is pulled or a stick is deflected past a quarter
  (`IsPadActive`).
- So the held device's timestamp keeps refreshing, and the other device can't win. The new `pad_held` test covers the pad side.
- (Older behaviour, unchanged: a pad with stick drift past a quarter would keep the pad for good.)

**No stuck state.**
- `Settle` runs every input tick (`BuildFrame`, menus included) and every glyph tick (`PromptsWantKbm`). So a held-back switch
  happens at most one frame after the 250 ms run out, even with no further input. That's the R flake the PR fixes.
- The timestamps start at `INT64_MIN/2`, so a device never used can't look recent.

**Thread safety.**
- `OnKbmInput` (UI listener and `BuildFrame`), `OnPadInput` (the pad filter on the polling thread), `Settle` and `IsKbm` all run under
  `g_switch_mutex`.
- `NowMs` is `steady_clock`, the same clock on every thread.

**The tests.**
- The new tests catch the key-after-pad and pad-after-key cases, and the held pad.
- **The suite** now checks 3 switches to ours and 2 back, including the step that failed before (R), and passes twice.

## Mutation log (scratch export, `kbm_logic_test`, all restored)

| # | Mutation | Result |
|-|-|-|
| S3 | `Settle` a no-op (the old behaviour) | KILLED |
| S4 | no hysteresis | KILLED |
| S5 | hysteresis 500 ms | KILLED |
| S1 | no "keyboard is the most recent" check on the switch to the keyboard | **survived** |
| S2 | no "pad is the most recent" check on the switch to the pad | **survived** |
| S6 | a tie switches to the keyboard (`>=`) | survived (a same-millisecond edge, harmless) |

**P6. Low/Medium (tests): the recency check isn't pinned.**
- Without it (S1), a pad player who simply stops touching the pad for 250 ms flips to keyboard prompts without pressing a key. S2 is the
  same the other way.
- The code is right, but nothing would catch a regression.
- **Fix:** a test where the pad is used, then nothing for 2 s, with `Settle` called every frame, and the prompts must stay on the pad. And
  the mirror for the keyboard.

### Verdict: fix/prompts-switch at 8c2ed6f - **merge**
- No oscillation, a held device keeps the prompts, nothing can get stuck, it's thread-safe, and the suite passes 13/13 twice.
- P6 is a small test addition and can follow.

# Review: PR #31 fix/kbm-title-enter at bfcaa1d (2026-12-10)

**Scope:** one commit on 820b175.
- `TitleStart`: on the title (last dialog shown `DG_Splash`, and the game paused), the keys bound to A press START. The choice is made
  on key-down and kept until release.
- `DeviceSwitch::OnPadPresence`: with no real controller (`GetPadInfo` for users 0-3), keyboard and mouse take over at once.
- Debug setting `eatlead_kbm.debug_fake_pad`; prompts suite runs P and E; logic tests.

**Method:**
- Read the diff, `eatlead_dialog_ops`, `game_state::Paused`, the resume walk's dialog listener, and the SDK's `GetPadInfo` (sdk-main2 306e250).
- Built bfcaa1d in my own worktree (`rv-kbm-title-enter`, Release, -j4). Unit tests all pass.
- `prompts_suite.sh` K R O P E in a fresh folder: **28/28 PASS**.
- A scratch autoplay run X (not committed), with the suite's logging:
  - Enter held 3 s on the title, then pad A into level 1.
  - START in the level's opening cutscene, then Enter on the pause menu.
- 11 logic mutations and 6 game mutations, each restored. The worktree is clean, and the clean binary was rebuilt afterwards.
- Load average about 27 throughout.

## The checks

**Title detection can't misfire on the pause menu, the other menus, or after a resume walk.**
- The flag is set on every show op: true for `DG_Splash`, false for anything else. Run X logged every show on the way:
  - Title to main menu: `DG_Splash`, START, `DG_AutosaveMessage`, *then* unpaused, then `DG_MainMenu`. So the flag is already false
    before the game unpauses, and the `Paused()` half is a belt.
  - Into the level: `DG_MemCardWait`, `DG_Difficulty`, the load screens, `DG_HUD`, `DG_BackgroundSave`, `DG_Cin_LevelName`.
  - Pause: `DG_Pause_Proxy`, `DG_Pause`, paused.
- The game is also paused between `DG_Difficulty` and the load, but the last dialog then is `DG_Difficulty`.
- Enter on the pause menu took its first item as A (`Show( DG_Options`), with no "title screen" line.
- The resume walk's listener never consumes an op (`return false` on every path), and every route the walk takes out of the title goes
  through the same shows.
- No listener can hide a show from the glyph listener: a consumed op still reaches the later listeners.
- **One loose match:** see T2.

**One Enter can't both start and pick a menu item.**
- Run X: Enter held 3 s.
  - "title screen: the A keys press START" logged once.
  - `DG_AutosaveMessage`, unpaused and `DG_MainMenu` came 1.5 s into the hold.
  - No `DG_MemCardWait` until the pad A, 5 s later.
- The latch is the guard. Mutations T1 (no latch) and T4 (release not reset) are both killed.

**Rebinding.**
- Run E: Enter moved to X, A on Space only. Enter leaves the title alone, and Space starts.
- Run R: A on G and Return.
- It follows the A binding, as the notes say. Esc is still START.

**The R hysteresis fix still holds.**
- `OnPadPresence(false)` only acts on the change from "present" or "unknown", not on every frame. So pad input still takes over with no
  controller, and the 250 ms wait still applies.
- P3 (act on every absent frame) is killed by three tests, including "a key inside the hysteresis waits".
- K's from-the-title counts (two switches to ours, two back) pass.

**Hot-plug, both ways.**
- **Unplug:** keyboard and mouse at once. `last_kbm_ms_` is bumped so `Settle` doesn't hand the game back (P2 is killed).
- **Plug in:** nothing until the pad is used.
  - My first mutation (P6, set `kbm_ = false` on plug-in) survived, but only because `Settle` immediately flips it back.
  - The real-world version, plug-in counted as pad input, is killed by "plugging one in does not switch by itself".
- **`GetPadInfo` is cheap:** the SDK only re-enumerates when a source's device revision changes. The XInput revision is an atomic, so
  there is no per-frame XInput call on empty slots.
- **Pads are filtered correctly:** the idle pad and the keyboard pad are `synthetic` and skipped. A UI block doesn't hide pads from
  `GetPadInfo`, so an open overlay never reads as "no controller".
- **Locks are fine:** `PadPresent` runs outside `g_switch_mutex` and `g_frame_mutex`, so there is no new lock-order edge with the pad
  filter.
- **Only on Linux, headless:** no real pad here. The Windows real-pad check the author lists is still open.

**The boot-time sheet swap.**
- With no controller, keys own the prompts from the first frame. So our words now go into the boot object (asset 00A2) on every boot,
  and the game then discards it.
- K's log:
  - "now shows the keyboard and mouse sheet" on F5D96F84.
  - 0.5 s later, "no longer holds the sheet" (dropped, nothing written).
  - Found again on asset 0111, and swapped.
  - Our texture (B5690000) is allocated once.
- This is exactly the path the PR #10 review forced on and probed: our texture stayed intact through 145 checks and two level loads, and
  no game path frees a texture through its fetch constant. So it is routine now, but already shown to be safe.
- The suite's loosened checks are right: "allocated once" is now any address, and "never finds the fetch constant holding something
  else" is now counted from the title. B5690000 is still in the 0xA0000000 physical view.
- **Shutdown errors are older than this PR:** "indirect buffer failed" and "Main XThread still running" show up in older suite logs too.

## Mutation log

**Logic** (`kbm_logic_test`, a scratch copy):

| # | Mutation | Result |
|-|-|-|
| P1 | `OnPadPresence` does nothing | KILLED (5) |
| P2 | no `last_kbm_ms_` bump | KILLED (3) |
| P3 | acts on every absent frame | KILLED (3) |
| P4 | unknown starts as "absent" | KILLED (2) |
| P5 | only acts after "present" | KILLED (2) |
| P6 | plug-in sets `kbm_ = false` | survived; `Settle` restores it at once, so harmless |
| P6b | plug-in counts as pad input | KILLED (1) |
| T1 | no latch | KILLED (2) |
| T2 | the title is always up | KILLED (3) |
| T3 | A kept alongside START | KILLED (3) |
| T4 | the latch is not reset on release | KILLED (3) |

**Game** (incremental rebuilds, `prompts_suite.sh`, plus run X):

| # | Mutation | Suite | Run X: pause-menu Enter |
|-|-|-|-|
| H1 | title = `Paused()` only | **0 FAIL** (K P E) | presses START (1 line) |
| H2 | title = `SplashShown()` only | 0 FAIL (K on a re-run; the first K run flaked under load, see T3) | A, fine |
| H3 | the flag is never cleared by another show | **0 FAIL** (K P E) | presses START (1 line) |
| H4 | `DG_Splash` never recognised | KILLED (K, 3) | - |
| H5 | `debug_fake_pad` ignored | KILLED (P, 3) | - |
| H6 | a pad always present | KILLED (K, 4) | - |

H2 surviving is fine (`Paused()` is the belt). H1 and H3 are not fine, see T1.

## Findings

**T1. Low/Medium (tests): the half of the guard that keeps Enter as A off the title is not tested.**
- H1 and H3 both make Enter (and Space) press START on the pause menu, which closes it instead of choosing the item. Both pass all five
  runs, because no suite presses an A key on a paused screen other than the title. The main menu runs unpaused, so K's "Enter takes
  the first item" check doesn't cover it.
- This is the fail-safe kind of guard: removing it doesn't crash, it just breaks the menu quietly.
- **Fix:** a suite step after a level load.
  - Steps: START in the level, then `key Return`.
  - Checks: `count_since 0` of the "title screen" line after the pause marker, and `Show\( DG_Options` after it.
  - Run X does exactly this (about 30 s more, through the new-game path in skips_D).

**T2. Low: `text.find("DG_Splash")` also matches `DG_Splash_Marketing`.**
- That name is in `Cinematics/596BCCDCA5E7B5DC.cin` and `Regions/3242642F7FFE7DDA.rgn` / `A74513058C58AFC5.rgn`. Next to it are
  `UI_Marketing_Splash` and `vo_sting_demo_*`, so it is the demo's "buy the game" screen.
- It was never seen shown in these retail runs. But if it is shown while the game is paused, Enter becomes START there.
- **Fix:** match the name with its delimiter. The printer emits `FullscreenUI.Show( DG_Splash, 1 handler `, so match `DG_Splash,`, or
  `DG_Splash` followed by a non-identifier character.

**T3. Info: one K flake under load.**
- During the mutation pass, one K run reported "the script ran without failures (matches=0)". The re-run passed, and the log was
  overwritten, so the step is unknown.
- Under the H2 mutation, K's path behaves the same as unmutated code (the flag is false before unpause), so the cause is load, not the
  change. Load average was about 27. Worth watching.

**T4. Nit:** in `mode = pad` with no controller, the log still says "no controller connected: keyboard and mouse", although keys do
nothing in that mode. Saying "no controller connected" alone would be accurate.

**Not checked:** a real controller on Windows (plug, unplug, Enter with a pad in). Linux headless has none, and Dan's PC was off limits for
this review.

## Verdict: PR #31 - **merge**
- Enter starts the game on the title and only there.
- It can't double-fire into the main menu, and it follows the A binding.
- The no-controller start keeps the R hysteresis fix.
- The boot-time swap is the already-probed safe path.
- Suite 28/28. Every load-bearing logic mutation is killed.
- T1 (add the pause-menu Enter step) and T2 (exact match) are small follow-ups. T1 is the one I'd want before the next change to this
  code.

# Re-review: PR #31 fix/kbm-title-enter at 080437a (2026-12-10)

**Scope:** bfcaa1d..080437a, one commit.
- **T1:** new prompts run M (`autoplay/prompts_pause.txt`): into level 1, START in the opening cutscene, then Enter on the pause menu.
- **T2:** `kbm::ShowsTitleSplash`, a whole-name match, with 9 unit cases.
- **T4:** the log line now reads "no controller connected".

**Method:**
- Built 080437a in `rv-kbm-title-enter` (Release, -j4). Unit tests all pass.
- `prompts_suite.sh` K R O P E M once, then M alone twice more, in a fresh folder. Load average was 27-30 the whole time.
- 8 mutations of `ShowsTitleSplash`, plus game mutations H1, H3 and H7, all restored. The worktree is clean, and the clean binary was
  rebuilt.

## T1: run M - kills both survivors, and it is deterministic enough

**It kills both survivors.**
- H1 (title = `Paused()` only) and H3 (the flag never cleared) each turn 4 M checks red: script, no START, `DG_Options` shown, no unpause.
- Each mutation fails three independent checks, so M doesn't depend on any single check.

**Is it deterministic?** Every step waits on the game except three plain `wait`s:
- `wait 1` before `press_until START`, which retries.
- `wait 3` in the cutscene before START.
- `wait 2` between "paused" and the single `key Return`.
- That last one is the only clock-based press. It is the same pattern as skips_D (`wait 2`, then a single press after the pause), which
  passed 13/13 at load 50 after the skip-gate fix.
- **It can only fail falsely, never pass falsely.** If the menu swallowed Return, `DG_Options` never shows and M fails. Under H1/H3 the
  START line is logged by our code whatever the menu does, so the mutant is killed either way.
- **Result:** M passed 3/3 at load 27-30. The pause-to-Return gap in the logs is 2.0 s, and Options showed within 15 ms of the key.

## T2: `ShowsTitleSplash` edges

**It is correct.**
- The function finds every occurrence (the loop goes on after a near miss) and needs a non-name character, or the end of the text, on both
  sides.
- `[A-Za-z0-9_]` are name characters. Anything else, including non-ASCII, is a boundary.
- The real title op text (`FullscreenUI.Show( DG_Splash, 1 handler `) still matches: K and P pass, with "title screen: the A keys press
  START".

**Mutations** (`kbm_logic_test`, a scratch copy):

| # | Mutation | Result |
|-|-|-|
| S1 | plain substring (the old code) | KILLED (3) |
| S2 | no left boundary | KILLED (1, `XDG_Splash`) |
| S3 | no right boundary | KILLED (2) |
| S4 | stops at the first hit | KILLED (1, the near miss then the title) |
| S5 | `_` is not a name character | KILLED (1, `DG_Splash_Marketing`) |
| S6 | digits are not name characters | survived |
| S7 | end of text is not a boundary | KILLED (1, bare name) |
| S8 | start of text is not a boundary | KILLED (1, bare name) |

- **S6 is a nit:** `DG_Splash2` would count as the title. No such name is on the disc.
- **H7** (the game build back on the substring match) passes K. That's expected: retail never shows the marketing splash, so the unit test
  is what pins T2.

## T4
The log text and the K check are updated, and the notes explain it. Fine.

## New finding

**T5. Medium (tests): a race in `prompts.txt`, which K and R both run, and which this PR added at bfcaa1d.**
- The steps are `wait_for eatlead: game_state: unpaused` and then `wait_for CurrentUI.Show\( DG_MainMenu`.
- The game logs the unpause and the `DG_MainMenu` show in the same frame. A `wait_for` only counts lines written after the previous one
  *ended*, so when the first match is noticed a few ms late, the main menu line is already behind the mark.
- **Seen in this run:**
  - K: unpaused and MainMenu at 35.516/.517, matched at .520, then "line 17: wait_for 'CurrentUI.Show\( DG_MainMenu' timed out".
  - R: the same at 10.390.
  - Both reported "script ran without failures (matches=0)".
- **That is 3 failures in about 10 K/R runs today.** My first-round T3 "K flake under load" was almost certainly this. I put it down to
  load at the time, which was wrong.
- Nothing else in the run is affected (the wait is soft and the script carries on), but the suite goes red at random.
- **Fix:** drop the `wait_for ... unpaused` line and wait only for `DG_MainMenu`, which comes after the unpause. K's `before "and the title
  takes it"` already checks the unpause.
- `prompts_pad.txt`, `prompts_enter_rebound.txt` and `prompts_pause.txt` don't chain two same-frame lines.

## Verdict: PR #31 at 080437a - **not yet**
- T1, T2 and T4 are done properly:
  - M kills both survivors and passed 3/3 under load.
  - The exact match is right at every edge that matters.
- But the suite this PR extends is now flaky (T5), at roughly 1 in 3 K/R runs at this load. The fix is deleting one line in
  `prompts.txt`. After that, re-run K and R a few times. Nothing else needs review.

# Confirm: PR #31 fix/kbm-title-enter at 6bc386d (2026-12-10)

**Scope:** 080437a..6bc386d is one commit, and it only touches `port/tests/autoplay/prompts.txt`:
- The `wait_for eatlead: game_state: unpaused` after Enter on the title is gone. Only the `wait_for CurrentUI.Show\( DG_MainMenu` is left,
  with a comment.
- No source changed (`git diff 080437a 6bc386d -- port/src` is empty), so my 080437a Release build is the right binary.

**Is the author's claim right that no other script has a same-frame pair?** Yes.
- Every pair left in the prompts scripts is "front-end map loading" followed by the title (`DG_Splash`, or "paused" in M). That's seconds
  apart: 7.9 s in the older G, T and D logs.
- I also checked every autoplay script, not just the prompts ones: every pair of consecutive `wait_for` lines, and `press_until` followed
  by `wait_for`. In the G, T and D logs, each pair is at least 1 s apart: the cinematic skip then the tutorial pause, unpaused then the
  next popup, the Intro movie after the map load.
- The one fast follower is "gameplay camera writes 5x/s". It repeats every second, so a missed first line is matched by the next.

**K + R, three passes back to back** (fresh folder, load average 31-33): 18/18 PASS each time, and no "timed out" line in any K or R log.

**Verdict: PR #31 at 6bc386d - merge.** T5 is fixed, and nothing else changed.
