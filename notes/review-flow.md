# Review: feature/flow (PR #6) at 1b34a66 (2026-12-07)

**Scope:** the commits on top of main, which includes the merged skips at `b86f999`:
- `59f2940`: the load waits and the shared game state
- `13ffea5`: pause and mute on focus loss
- `bfb5297`: the thread-safety fix for the current map
- `7db8d6b`: the boot-cost change and the flow suite
- the notes commits

**Method:**
- Read every changed line, and checked the hook registers against the generated code.
- **Not touched:** the flow worktree (the fps session works there) and Dan's PC.
- **Not run:** the headless flow suite and my own mutations of it. They need a full port build
  plus game runs, and the only port build I had going was the SDK fresh-clone test. Everything below
  comes from reading, except where a line says otherwise.

## What I checked and found sound

### The hook registers
- `EatleadStateWorldTick` is at `0x8225E06C`, one instruction after the cutscene feature's
  `0x8225E068`.
- The instruction at `0x8225E068` is `clrlwi. r31,r11,24` (`eatlead_recomp.0.cpp:17034`), so r31
  really is the "paused" byte at the new address.
- The two features use different addresses, as the file's header says.

### The load-wait patch can't plausibly hit the wrong memory
- **The match:** a candidate must hold all of these:
  - the full 18-byte name, NUL included
  - the name hash `0x00112149` at +0x24
  - the 8-byte float type ID at +0x28
  - **and** the retail value `2.0f` at +0x50
- That's about 30 exact bytes plus the value before the 4-byte write. A wrong address would need a
  forged copy of the variable record.
- **Addressing goes through the SDK:** `LookupHeap`, `QueryProtect` and `TranslateVirtual`. So the
  `0xE0000000` view's host offset is handled by the SDK, not hand-computed as in kbm.
- **A narrower search can only miss, never mis-write.** Restricting the first pass to
  `0xE0000000+` can only fail to find a copy. When that happens, the fallback scans the rest, and
  F3 covers its cost. The search range doesn't widen what may be written.
- **Repeat scans are harmless:** a copy already at 0 is counted but not written again.
- **The save-message hold:** `sub_8216C8C0` returning 0 only shortens how long the message shows.
  The save itself is not affected, and the suite checks the hold comes back with the setting off.

### The focus pause is conservative
- **It presses START once per focus loss, and only when every one of these holds:**
  - in a level, not the front end
  - the world ticked in the last 150 ms, so not loading or in a modal menu loop
  - not already paused
  - no movie playing
  - not in a cutscene the content marks skippable (where START would skip it)
- **Focus returning first** clears the pending pause, so nothing happens.
- **Menus, cutscenes and loading:**
  - The pause menu, and any in-level menu that sets the pause flag, block it ("already paused").
  - Loading and modal loops block it ("not ticking").
  - Movies and skippable cutscenes block it.
  - In a non-skippable cutscene START opens the pause menu, as the skips feature relies on.
  - See F2 for the screens this can't rule out.
- **The KBM pointer:** the SDK frees the pointer when focus goes and re-applies the mode KBM last
  asked for when it comes back, and KBM drops its own input while unfocused. There is also a useful
  ordering:
  - KBM's pad-activity check runs inside the XInput wrapper `0x82268C50`.
  - The synthetic START is ORed in afterwards by `eatlead_pad_inject` (`0x820AE72C`).
  - So the focus pause's START never counts as pad use, and never flips KBM to the pad.
- **Threads:**
  - Frame callbacks and `Paused` / `WorldTicking` / `MoviePlaying` run on the guest main thread
    (PlayMovie calls InputTick, so it's that thread too).
  - The map name crosses threads under `g_map_mutex` (`bfb5297`).
  - Map callbacks, and so the load-wait scan, run on the thread that opens the file. The header now
    says so. The scan only uses thread-safe SDK calls and settings.

### Settings
- `no_min_load_time` is `kRequiresRestart` and is read at each map open. Restart-only matches its
  text, because a patched value stays in memory.
- `no_save_message_hold` and `pause_on_focus_loss` apply at once, as they say.
- `apu.mute_unfocused` is set with `Set()` before launch, which is the title layer, so the config
  and CLI still win (the same mechanism as the SDK review checked).

## Findings

**F1. Low: `game_state::CutsceneActive` reads the cine manager without the check that skips' S5 fix
added.**
- **Where:** `eatlead_game_state.cpp:93`. It reads `[manager]+0xF8` and `+0xC4` without the
  committed/readable check that `eatlead_cutscenes.cpp` now does (`Readable()`).
- It only runs while a focus pause is pending, so the exposure is small. But it duplicates
  reviewed code and leaves out the fix.
- **Fix:** move `ActiveCineManager` (with its check) into `game_state`, and have the cutscene
  feature use it too.

**F2. Low, PLAUSIBLE: other in-level screens where START means something else.**
- The guards rule out the pause menu, loading, modal loops, movies and skippable cutscenes.
- Not ruled out: a screen that keeps the world ticking without setting the pause flag, but gives
  START its own meaning. For example a death or "retry from checkpoint" screen, a mission-complete
  summary, or a tutorial popup.
- **If one exists:** alt-tabbing there presses START for the player, for example a retry or
  continue, while they're away.
- **PC check (5 minutes):** alt-tab on the death screen, on the level-end screen, and with a
  tutorial popup showing. The log line `focus: pressed START to pause (…)` shows when it fired.
- **If any fires wrongly:** add that screen's flag to `CanPauseNow`, or require "the gameplay
  camera ran this frame". That's the same signal the KBM review's B1 fix needs, so one shared
  `game_state::GameplayCameraActive()` would serve both.

**F3. Low: the fallback scan of the whole low address space.**
- **When:** `found == 0` in `0xE0000000+`. It then scans `0x10000`–`0xE0000000` page by page,
  which is the ~1.7 s cost that `7db8d6b` removed from boot, on the map-opening thread.
- **The cost:** a level whose script data isn't resident yet at its map open pays that stall, which
  is close to the 2 s the feature saves.
- **A crash window:** those virtual heaps can be decommitted by another guest thread between
  `QueryProtect` and the byte loop over the page. On the host that's an access violation.
  - The physical views at `0xE0000000+` are always host-mapped, so the primary scan doesn't have
    this window.
  - Rare, but a crash during a level load is a bad failure mode.
- **Fix:** drop the fallback and log "not found" (the next map open tries again). Or run it at most
  once per boot. Never scan the low virtual heaps from a non-game thread during loads.

**F4. Info: the write-permission check isn't symmetric.**
- The value's page is checked for `Write` only when the record crosses a page boundary. In the
  same-page case only `Read` was checked.
- Harmless given the match above, but checking `Read|Write` on the value's page in both cases
  makes the guard say what it means.

**F5. Info: the author's surviving mutation is effectively equivalent.**
- It removes the re-check of `pause_on_focus_loss` while a pause is pending (`eatlead_focus.cpp:69`).
- In real use the setting can only change in the overlay. The overlay needs focus, and regaining
  focus clears the pending pause first. Config files aren't reloaded live.
- **The branch is only reachable with `debug_fake_focus_loss_s`,** where the window still has focus
  while "unfocused". Either delete the branch, or test it in run L by turning the setting off
  through the overlay path while faked.

**F6. Info: no unit tests for the flow logic.**
- `CanPauseNow` and the pending/clear rules are tested only through headless runs. The skips and kbm
  branches moved their decisions into a header with unit tests; doing the same here would let these
  guards be mutation-checked in seconds.
- **The defaults are on:** `pause_on_focus_loss` and `apu.mute_unfocused` both default on. That's
  reasonable, but dual-monitor pad players will see one pause each time they click the other
  screen. It's worth a line in the setting's text.

## Verdict: feature/flow - **merge after F1, then the F2 PC check**

- **Load waits:** the patch is precisely targeted, and the narrowed search can't write to the
  wrong place.
- **The focus pause** is carefully guarded, and its interaction with KBM is correct by
  construction.
- **The thread-safety fix** covers the one shared field.
- **Before merging:**
  - **F1:** share the checked cine-manager read. It's small.
  - **F2:** the short PC check. If a screen misfires, gate on the same "gameplay camera ran"
    signal KBM needs.
- **Soon after:** F3 (drop or limit the fallback scan) and F6 (move `CanPauseNow` into a tested
  header).

---

## Re-review: feature/flow at 2884d8d (2026-12-07)

**Scope:** the fix commits for F1 to F6:
- `7bde349`: F1
- `6335a4a`: F2, F5, F6
- `423406d`: F3, F4
- `8449ab9`: the tests
- `2884d8d`: the notes and the F2 PC check

**Method:**
- Read the diffs, and checked the new hook address against the generated code.
- Ran the unit tests (`run_unit_tests.sh`: cutscenes + focus, all pass) and 8 mutations of my own,
  all on a scratch export.
- Not run: the headless suite. Not touched: Dan's PC and the flow worktree.

### Each finding

- **F1: fixed.**
  - `game_state::ActiveCineManager()` checks `[manager, +0xFC)` is committed and readable before
    reading it, and logs an index above 1 once.
  - The cutscene skip now calls the same function (`eatlead_cutscenes.cpp:84`), so there is one
    copy.
  - The `+0xC4` skippable byte falls inside the checked range.
- **F2: fixed in mechanism.** One assumption is still untested on the PC (G1).
  - The new signal is a mid hook at `0x82259A98`.
  - In `gcValCameraVariable::set`'s jump table (`eatlead_recomp.19.cpp:16242`), that is the case
    holding `stfs f31,272(r11)`: the store to state +0x110, **variable 9 only**. Every other
    variable goes to a different case, so the hook can't count other camera writes.
  - KBM's raw aim writes +0x110 directly, not through the setter, so it can't feed the signal.
- **F3: fixed.**
  - Only `0xE0000000+` is scanned. A miss is logged as a warning and retried at the next map open.
  - The low virtual heaps are never scanned, so the decommit crash window is gone.
- **F4: fixed.** The value's first and last byte are both checked readable and writable in every
  case. The record is at most 0x54 bytes, so it spans at most two pages, and both are covered.
- **F5: fixed.** The unreachable re-check is gone, and the setting is now just an input to
  `FocusPause::OnFrame`.
- **F6: fixed.**
  - `WhyNotPause` and `FocusPause` live in `eatlead_focus_logic.h`, with
    `tests/focus_logic_test.cpp`.
  - All 8 of my mutations are killed (table below), including moving the camera gate ahead of the
    cutscene rule (M2). That ordering matters: START pauses in a cutscene that can't be skipped,
    where the player camera isn't running.
  - The setting's text now mentions clicking another monitor.

### The 150 ms camera gate

**Can it miss a legitimate pause? Not permanently.**
- The pause stays pending for as long as the window is unfocused, and START is pressed on the first
  frame the gate passes. The gate checks a 150 ms window, while variable 9 is written every frame
  (30–61 per second at either frame rate). So a hitch only delays the pause.
- A pause is lost only if some gameplay state never writes variable 9 for the whole time away.
- **Not measured:** zoomed (a second camera state is pushed), on a turret, in cover. The author
  measured normal gameplay, the cutscene, the pause menu and the popups.
- In those states the result is a pause that comes late. The game never gets a wrong START, which
  is the right way for this guard to fail.

**Can it fire on a death or level-end screen? It shouldn't, but that's still an assumption (G1).**
- The gate holds only if those screens don't run the player camera script.
- **The PC check didn't test the gate:**
  - The tutorial popup pauses the game, so the old "already paused" guard held it.
  - The flowG run shows that gameplay does pass the gate.
  - The two screens the gate was added for, death and level-end, couldn't be reached by script.
- If the death screen keeps the player camera running (a follow-cam on the body behind the retry
  text, for example), the gate passes there and START goes to that screen.

### New findings

**G1. Low: the death and level-end screens still need one real check.**
- When Dan is back: in level 1, let the enemies kill you, then alt-tab during the death screen.
  Also try once on a level-end screen.
- `eatlead_debug.log_game_state` prints "gameplay camera writes N/s". **0/s there means the gate
  covers it.** Anything else means it doesn't, and what the log shows next settles it.
- **If it doesn't hold,** require that the player character is alive, or that the HUD is up. The
  skips notes list candidate flags.

**G2. Low: the confined scan can miss copies allocated through the other two physical views.**
- **Why it's safe to read:** the claim is right that `0xE0000000+` is always host-mapped.
  `0xA0000000–0xBFFFFFFF` (64 KB pages) and `0xC0000000–0xDFFFFFFF` (16 MB pages) are views of the
  same physical memory and are always mapped too.
- **Why it can miss:** each view's heap keeps its own commit table. Physical memory allocated with
  64 KB or 16 MB pages reads as committed only in its own view. Through `0xE0000000`, `Readable()`
  says "not committed", and the scan skips it.
- **What's been measured:**
  - Every boot measured put the script data in the 4 KB-page view (`0xF5D8…`, `0xF97E…`). That
    is the game's own allocation call, so it's likely the same for every map.
  - But the flow suite checks the patch only on level 1.
- **The cost of a miss:** a silent 2 s loading screen on that map, with only a WARN in the log.
- **Fix, cheap and just as safe:** when `0xE0000000+` finds nothing, also scan `0xA0000000` and
  `0xC0000000` with each view's own `QueryProtect`, deduplicated by physical address. It still
  never touches the low virtual heaps.
- Also have the PC playthrough log the count per map, so any "not found" shows up.

### Mutation log, flow re-review (scratch export, `focus_logic_test`, all restored)

| # | Mutation | Result |
|-|-|-|
| M1 | camera gate removed | KILLED |
| M2 | camera gate checked before the cutscene rule | KILLED |
| M3 | "not in a level" ignored | KILLED |
| M4 | "loading or a modal loop" ignored | KILLED |
| M5 | movie ignored | KILLED |
| M6 | a skippable cutscene gets START | KILLED |
| M7 | pending kept after focus returns | KILLED |
| M8 | START pressed every frame while pending | KILLED |

### Verdict: feature/flow at 2884d8d - **merge**

- F1 to F6 are closed, the gate is hooked on exactly the store it claims, and the decision logic is
  now covered by tests that kill every mutation I tried.
- Both remaining items fail safe, so neither blocks a merge:
  - **G1** can only show up as START on a screen the gate fails to recognise. It needs the real
    death-screen check when Dan is back.
  - **G2** can only show up as a missed patch, meaning a 2 s load. Widening the scan to the other
    two physical views is cheap and closes it.
- Do G1's check before the first playtest build ships with `pause_on_focus_loss` on by default.

# Review: fix/skip-gate-under-load at 5c2b5c2 (2026-12-08)

**Scope:**
- `a233ba7`: skips suite D and E on autoplay, with windows bounded by markers
- `5c2b5c2`:
  - the skip timeouts also count pad polls
  - the shared autoplay harness: a press lasts at least two pad reads, plus `press_until` and `set`
  - the flow runs moved to autoplay scripts

**Method:**
- Read every changed line, and the SDK's `SettingsRegistry::SetText`.
- Ran the unit tests and 10 mutations on a scratch export, plus a probe of my own against `SkipMachine`.
- Built 5c2b5c2 in my scratch clone (-j4) and ran `autoplay_suite.sh`, `skips_suite.sh` and `flow_suite.sh`: **57 PASS, 0 failures.** No
  run hit the harness's 10 s "did not read the pad" give-up.
- Everything scratch was deleted afterwards. No worktree touched, Dan's PC not touched.

## The gate still never skips without Y
- Only `paused && idle && pressed & Y` enters `ClosingMenu`, and only `SkipPending` forces CinematicSkip's gates. The change touches
  neither; it only makes the two timeouts longer.
- **The new test `TestSlowFramesNeverSkipWithoutY` is a good one.** It runs 54 cases: START held, tapped and pressed twice, latched,
  modal and no-pause, frames from 16 ms to 1.2 s, with stalling world ticks. None forces the gates, presses B or leaves the idle state.
- **G6** (any button in the pause menu asks for a skip) is KILLED.

## Can a stalled game hold a pending skip forever?
- **In the same cutscene: yes, with no time bound now.** The timeout needs both 3 s *and* 180 polls. My probe: Y, then 60 s of world
  ticks with no pad reads, and the skip is still pending and forced.
  - That's harmless. It fires only when CinematicSkip next runs, and the player asked for it. If the game is fully stalled, nothing runs
    anyway.
  - When pad reads resume, the time bound is back in game time, as intended (`TestSlowGameKeepsYSkip`).
- **Into the next cutscene: no, but the guard isn't tested (F1).**
  - With the pad not read, only `OnWorldTick`'s "cutscene ended" check drops a pending skip. My probe confirms it does: the next cutscene
    starts with nothing pending.
  - **With that guard removed (G7), the pending skip carries into the next cutscene and skips it without Y,** and every committed test
    still passes.
  - Before this PR the 3 s clock also bounded it. Now that guard is the only one in the stalled-pad case.

## The harness changes don't weaken the other suites
- **`press` and `stick`** now last `max(the given time, 2 pad reads)`. On a normal machine that's the same duration; on a starved one it
  is longer, never shorter.
  - If the game stops reading for 10 s (a load), the press goes on with a warning, so a script can't hang.
  - The FOV (`fov.txt`) and prompts (`prompts.txt`) scripts use only `press`, `wait`, `wait_for`, `key` and `marker`, so they can only
    get more reliable. They aren't on this branch, so I couldn't run them here.
- **`set`** uses the runtime-layer `SetText`, which fails on an unknown name (`Find`). The "unknown setting is a failure" claim holds,
  except for a *removed* alias, which the registry accepts silently.
- **`press_until`** presses again whenever the line doesn't come within `every`. So `every` must be longer than the menu's own latency,
  or a slow menu gets a second press. Also, a matching line from *before* the press (since the previous `wait_for` mark) satisfies it at
  once. Worth one line in `notes/autoplay.md`.

## Mutation log (all restored)

| # | Mutation | Result |
|-|-|-|
| G1 | pending timeout back to time only | KILLED |
| G3 | closing timeout back to time only | KILLED |
| G6 | any button in the pause menu asks for a skip | KILLED |
| H1 | a press ignores pad reads | KILLED |
| H2 | `press_until` presses once | KILLED |
| H3 | a failed `set` isn't a failure | KILLED |
| G2 | pending timeout counted in polls only | **survived** |
| G4 | closing timeout counted in polls only | **survived** |
| G5 | the poll count not reset on a state change | **survived** |
| G7 | the world tick no longer drops a pending skip at the cutscene's end | **survived** (see F1) |

## Findings
**F1. Low/Medium (tests): the stalled-pad guard has no test.**
- Add my probe as a unit test: Y → pending, then world ticks with no pad polls through the cutscene's end and into a new cutscene, then
  polls resume, and `ForceSkip` must be false.

**F2. Low (tests): the "and" in the timeouts isn't pinned.**
- G2/G4 (polls only) would give up early if the game polled the pad more than 60 times a second.
- G5 (no reset) would count the polls from before Y, which turns the timeouts back into time only.
- **Fix:** add a fast-poll case (for example 4 polls a frame) where the skip must survive 3 s, and one with many polls before Y where it
  must still survive on a slow machine.

**F3. Info:** document `press_until`'s re-press and mark behaviour (above).

## Verdict: fix/skip-gate-under-load at 5c2b5c2 - **merge**
- It can never skip without Y (54 slow-frame cases), and Y now survives a starved machine.
- A pending skip can't leak into another cutscene, by the world-tick guard. My probe confirms it, but F1 should make that a committed
  test.
- The harness changes only make presses more robust, and the three suites here pass 57/57.
- F1 and F2 are test additions and can follow.

## Re-review: test/skip-gate-f1-f2 at a5b4949 (2026-12-08)

**Scope:** tests only. Three new cases in `cutscenes_logic_test.cpp`, a `polls_per_frame` knob in its `Game` harness, and the
`press_until` doc line.

**The tests are meaningful.**
- **F1:** `TestPendingDroppedAtCutsceneEndWithoutPolls` is my probe turned into a test.
  1. Y → pending.
  2. Then world ticks with **0 pad polls**: the cutscene ends, and a new one starts.
  3. `ForceSkip` must be false.
  4. Then the pad is read again, and nothing may be forced.
- **F2, fast poller:** `TestFastPollerKeepsFullTimeouts` polls 4 times a frame. It reaches the poll counts at 1.5 s and 2.5 s, and the
  menu and the pending skip must still have their 2 s and 3 s, then give up after them. That pins the "and" in both directions.
- **F2, polls before Y:** `TestPollsBeforeYDoNotCount` runs 10 s at full speed (625 polls) before Y, then a slow machine, with both a
  latched and a modal pause. The skip must survive, so the count has to restart at the state change.
- **F3:** `notes/autoplay.md` now says that `press_until` presses again after each `every`, and that a line logged before the press
  counts.

**The mutation claims hold.** I reran my own mutation script on a scratch export of a5b4949. The baseline passes, and:

| # | Mutation | Before | Now |
|-|-|-|-|
| G1 | pending timeout back to time only | KILLED | KILLED |
| G2 | pending timeout counted in polls only | survived | **KILLED** |
| G3 | closing timeout back to time only | KILLED | KILLED |
| G4 | closing timeout counted in polls only | survived | **KILLED** |
| G5 | the poll count not reset on a state change | survived | **KILLED** |
| G6 | any button in the pause menu asks for a skip | KILLED | KILLED |
| G7 | the world tick no longer drops a pending skip at the cutscene's end | survived | **KILLED** |

### Verdict: test/skip-gate-f1-f2 at a5b4949 - **merge**
