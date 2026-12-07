# Review: feature/skips and feature/installer (2026-12-07)

An independent review against main (47831a7). I didn't write either branch, and I took nothing in their
notes as proof without checking it. I changed no files on either branch, made no commits and pushed nothing.

- **feature/skips** was reviewed at 68d3fa1, in worktree `/srv/apps/matt-hazard-wt/skips`.
  - I ran one mutation there and restored it (byte-identical, `git status` clean afterwards).
  - I then rebuilt the Release binary from the restored source.
- **feature/installer** was reviewed at 90e28e5, the committed branch.
  - Another session (`matt-hazard-installer`) is editing that worktree right now, on uncommitted updater
    work. So I didn't build, stash or mutate anything there.
  - Instead, I exported the committed tree with `git archive` into my scratchpad, then built and
    mutated it there.

Severity scale: **High** means it breaks the normal path or loses or damages data. **Medium** means a real
defect with a plausible trigger. **Low** means an edge case, a cosmetic problem, or a gap in hygiene.

---

## 1. feature/skips

### What I checked and found sound
- **Register and address assumptions, checked against the generated code:**
  - **0x8225E068:** r11 is the paused flag, and it goes through `clrlwi. r31,r11,24`.
  - **0x8225F434:** r11 is `lbz 196(manager)`, the skippable byte, at offset 0xC4.
  - **0x8225F4AC:** r11 is the trigger.
  - **0x8225F520:** r31 is the controller, and this point is past the 1.5 s gate.
  - **0x8225D9AC:** r17 is the skippable argument, moved from r5.
  - **0x8225DCA4:** this is the skip check in the movie loop.
  - **0x820AE72C:** r29 is the per-pad XINPUT_STATE in the global array `0x8244BC28+24`, with a 48-byte
    stride. r30 is the user index.
- **Endianness:** `wButtons` is read and written as big-endian bytes, and `Load32` byte-swaps. Both are
  correct. B is 0x2000 and Y is 0x8000, the standard XInput values.
- **Return values:** PlayMovie returns 1 when the movie ends, 2 when it is skipped and 3 when pause
  blocks it, which matches `addi r3,r11,1`.
  - Both script-node callers pass the result straight through.
  - Retail-skippable movies already return 2 through the same node classes. So forcing more movies to
    be skippable shouldn't reach an unhandled result.
- **`eatlead.fps` moving from `kLockedInGame` to `kRequiresRestart`:** I checked the SDK.
  `Setting<T>::Commit` stages the new value and leaves `Get()` on the published one until restart
  (`setting.cpp:621`, `setting.h:840`). So the "applies after a restart" help text is true, and
  `Want60()` can't flip mid-game. The same holds for `skip_intro`.

### Findings

**S1 - Medium - the in-engine skip path has no tests, and a regression in its main guard goes unnoticed**
`port/src/eatlead_cutscenes.cpp:294` (and :303)
- **Mutation I ran:** I removed `g_state == SkipState::kSkipPending` from `EatleadCutsceneSkippableGate`,
  rebuilt, and ran the authors' own suite (`skiptest/suite.sh`, runs A, B and C).
  - Result: **12/12 PASS, so the mutation survived.**
  - With that mutation, START would skip every cutscene instead of opening the pause menu. That is the
    exact regression the design is meant to prevent.
- **Coverage:** the suite only checks the movie hooks and the hit counts.
- **Where the tests live:** the suite isn't committed. It lives in another session's scratchpad
  (`/tmp/claude-1000/.../5a0a7cb2.../scratchpad/skiptest`), so it will disappear.
- **Fix:**
  - Commit the suite under `port/tests/` or `tools/`.
  - Move the state machine (pad edge → ClosingMenu → SkipPending → Idle, plus its timeouts) into a pure
    function that takes inputs (`paused`, `in_cutscene`, `buttons`, `now`). Then unit-test it,
    including "START with no request never opens the gate".
  - The Windows check the notes already ask for (the Sonny Tang cutscene) is still required before
    merging.

**S2 - Low/Medium - a ClosingMenu that went stale can fire a skip long after the player gave up**
`port/src/eatlead_cutscenes.cpp:220-224`
- The world-tick hook checks `!g_paused` before it checks the ClosingMenu timeout. The timeout is only
  evaluated inside the world tick.
- **Scenario:**
  1. The pause menu runs a modal loop, so the world tick stops. The code expects this case, which is
     why it has the 150 ms gap fallback.
  2. The player presses Y, and the injected B fails to close the menu.
  3. The state sits in ClosingMenu for any length of time, and no prompt shows, because the prompt
     needs Idle.
  4. Minutes later the player resumes with START. The first world tick sees "unpaused" and moves to
     SkipPending, so the cutscene skips although nobody asked for a skip just then.
- **Fix:** check `now - g_state_since > kCloseMenuTimeout` first, before the `!g_paused` transition. Also
  time out from the pad-poll hook, which keeps running in modal loops.

**S3 - Low - turning the setting off mid-request leaves the state machine armed**
`port/src/eatlead_cutscenes.cpp:214`, `:240`
- **Scenario:**
  1. `Enabled()` goes false during ClosingMenu or SkipPending. The setting applies immediately, from
     the overlay.
  2. Both hooks return early. That freezes `g_state`, and `g_close_menu_polls` keeps its count.
  3. The setting is turned back on during a later cutscene.
  4. The CinematicSkip gate and trigger hooks can force a skip on a frame before the world tick
     times the stale state out. A pending B can also be injected.
- **Fix:** when `!Enabled()`, reset `g_state = kIdle`, `g_close_menu_polls = 0` and `g_paused`
  tracking before returning.

**S4 - Low - Y during a frame hitch skips the cutscene without the pause menu**
`port/src/eatlead_cutscenes.cpp:267`
- `paused` is also true when the world tick hasn't run for 150 ms, for example during a streaming hitch
  in a cutscene.
- **Scenario:** Y pressed during the hitch → B injected → ClosingMenu → the next tick is unpaused →
  SkipPending → skip. The player only pressed Y, but the prompt says "START, then Y".
- **Fix:** only accept Y when `g_paused` was latched, or the gap is above, say, 500 ms *and* a
  START press was seen first.

**S5 - Low - assumption: the guest pointer read in every pad poll**
`port/src/eatlead_cutscenes.cpp:105`
- `ActiveCineManager` reads the address `[manager]+0xF8` on every pad poll and every world tick,
  including front-end and loading frames.
- The game itself only reads it inside CinematicSkip. A stale or freed `manager` pointer during a level
  unload would be read at an arbitrary guest address. Guest memory is mapped, so this is unlikely to
  fault, but the value read would be junk.
- Headless front-end runs show no problem.
- **Fix:** check that `manager` lies in the guest heap range before dereferencing it. Also log
  once if `index > 1` is ever seen.

**S6 - Low (cosmetic) - the "START, then Y" hint comes back during the skip**
`port/src/eatlead_cutscenes.cpp:285`
- The Y press sets `g_hint_until = now + 4 s` (any press counts). After the skip starts,
  `ShowPrompt(kNone)` clears the prompt, but the next poll in the still-running, fast-forwarding cutscene
  shows `kPauseThenY` again until the 4 s are up.
- **Fix:** suppress the hint while `g_state != kIdle`, and for the rest of the cinematic once
  `skip_started` has fired for it.

**S7 - Low - the movie prompt text hasn't been verified**
- The prompt says "A / START  Skip". In the notes' own words, the byte PlayMovie polls (`+0x3C5`) "goes
  to the input investigation".
- The notes never show that A actually skips. Confirm it on hardware, or say only "START".

### Verdict: feature/skips - **merge after fixes**
- **Fixes before merging:**
  - S2 and S3 are small and contained.
  - Commit the test suite (S1).
- **Hardware check:** the merge is gated on the Windows check the notes already list. START in the Sonny
  Tang cutscene must still pause, and Y must close the menu and skip.
- The intro skip (`eatlead_skip_intro.cpp`) is clean and could go in on its own now.

---

## 2. feature/installer (milestone 1)

### What I checked and found sound
- **No game data:** the branch contains no binary files (`git diff --numstat` shows none). The manifest
  holds sizes, XXH3-128 hashes and names only, and `.gitignore` covers `*.iso`, `*.xex` and `game/`.
- **Verify mode writes nothing,** and a test covers that. A folder used in place is only ever hashed.
  "Start over" deletes only when the choice is a copy.
- **Target inside the source, or the source inside the target, is refused** (`IsWithin`).
  - My mutation turned `wizard_never_installs_into_a_folder_with_other_files` red, so this guard is
    tested.
- **Path checks:**
  - XDVDFS names containing `/`, `\`, `.` or `..` are refused.
  - Manifest paths containing `..`, `\`, `:` or a leading `/` are refused.
  - Directory loops and oversized directory tables are refused.
- **Cancel:** it is checked between 4 MB chunks, and `.partial` files are removed. Each file is renamed
  into place only once it is complete. The journal is append-only and records the rename after it
  happens, so a crash re-copies at most the files written since the last sync.
- **The one-shot settings:** `installer.run_wizard` and `verify_on_next_start` really do clear.
  - `Reset` commits at the default layer, and `Save` drops default-layer entries from the file
    (`toml.cpp:230`).
  - The launcher's `kTitle`-layer `app.root`, `user_root` and `cache_root` are never written to the
    config file.
- **SDK order:** the SDK calls `OnConfigure` before it loads the config file (`app.cpp:379` then `:396`).
  So moving `app.root` to %APPDATA% does take effect, and the file is read back from there.
- **Tests:** the authors' suite builds standalone and passes 28/28.

### Findings

**I1 - Medium (security) - a file name in a disc image can write, or delete, outside the install folder on Windows**
`port/launcher/core/game_source.cpp:129`, `core/install_job.cpp:68`, `:354`, `:143`
- **Files outside the manifest are copied:** every file in the source that isn't in the manifest is still
  copied (`++report_.extra_files`, which counts and copies it).
- **Names aren't sanitised:** XDVDFS names are only checked for `/`, `\`, `.` and `..`. On Windows,
  `target / "C:foo"` *replaces* the target, because the right-hand path has a root name. So a
  top-level image entry named `C:version.dll` is written to the current directory of drive C:.
  When the game is launched from its folder, that is the exe directory, which makes it a DLL-planting
  route.
- **Deletion has the same flaw:** `DeletePartialInstall` replays the journal's paths through the same
  join, so "Start over" can delete outside the target.
- **Who it affects:** players often get ISOs from places they shouldn't trust, and the
  `default.xex` hash check doesn't stop extra entries.
- **Fix:**
  - Only copy files that are in the manifest. Skip the extra files, or put them behind an explicit
    advanced option.
  - Also reject names containing `:`, `<>"|?*`, control characters, trailing dots or spaces, and
    reserved device names (`CON`, `NUL`, `COM1` and so on).
  - In `TargetPath`, assert that `(target / rel).lexically_normal()` still starts with the target. Do
    the same in `DeletePartialInstall`.

**I2 - Medium - the space check blocks repairs and reinstalls over an existing install (a guard blocking the normal path)**
`port/launcher/core/install_job.cpp:101`, `:322`, and `core/wizard_model.cpp:50`, `:63`
- `BytesStillNeeded` and the job's own check subtract only the files the *journal* lists as done.
  `Finalize` deletes the journal once the install succeeds.
- So reinstalling or repairing into an existing install folder demands the full 5.9 GB plus 1 GiB
  *on top of* the 5.9 GB already in that folder. Yet the files are overwritten in place, one at a time
  (the real overhead is about one file, at most 166 MB).
- **Scenario:**
  1. default.xex gets corrupted, so `CheckInstall` reports kChanged and the wizard opens.
  2. The player picks the ISO. The target is the existing install (it holds our marker), and the disk
     has 3 GB free.
  3. **Next** stays disabled: "7.0 GB needed".
  4. The only way out is to delete the install by hand, which is the destructive workaround.
- **The same over-count applies when a resume is refused** because the stamp changed, for example after
  the ISO was copied elsewhere.
- **Related:** on kChanged and kGameMissing, the wizard defaults the target to `DefaultGameDir()`
  rather than `existing->game_path`. A player with a custom location gets steered into a second 5.9 GB
  copy.
- **Fix:**
  - When estimating, count only files whose target is missing or has the wrong size, plus the largest
    file in the work list as `.partial` headroom.
  - Default the target to `existing->game_path` when `existing->kind == kCopy`.

**I3 - Medium - the space-check tests never test the refusal: three guards survive mutation**
`port/launcher/tests/test_install.cpp:171`
- Despite its name, `install_refuses_when_space_is_short` only checks the arithmetic in
  `BytesStillNeeded`.
- I ran these mutations on the exported tree, restoring each one exactly. All three survived (28/28 still
  pass):
  - `if (!ec && space.available < needed + kSpaceHeadroom)` changed to `if (false)` in
    `InstallJob::Run`.
  - `CanStart()` with `&& Space().enough` dropped.
  - The `fs::remove(target / kMarkerName)` at the start of a copy removed. That is the fail-safe that
    stops a half-overwritten install from still counting as installed.
- The authors' list of 13 killed mutations doesn't include any of these three.
- **Fix:**
  - Make free space injectable: a `std::function<std::optional<uint64_t>(path)>` in the plan or the
    model.
  - Assert that the job fails, and that `CanStart()` is false, when space is short.
  - Add a test: install, then start a second copy, kill it mid-way, and assert that
    `CheckInstall != kOk`.

**I4 - Medium - updater settings and the "Check for updates" tick box do nothing in milestone 1**
`port/launcher/ui/launcher_settings.h:25-46`, `ui/wizard_dialog.cpp` (the Done page), `ui/launcher.cpp:114`
- The committed branch has no updater code. Yet these settings are registered and listed in the PC
  Settings menu:
  - `updater.check_on_startup` ("Check GitHub ... Only GitHub is contacted")
  - `channel`
  - `check_interval_hours`
  - `keep_previous_version`
  - `rollback_on_next_start` ("Go back to the previous version on the next start")
- The Done page offers "Check for updates when the game starts". None of these do anything.
- This is settings that don't do what they say. A player who ticks rollback gets nothing.
- The updater is being written right now in the worktree, but it isn't committed.
- **Fix:** don't merge milestone 1 with them registered. Either register them in the commit that
  implements them, or hide them (`kDebugOnly`) and drop the tick box until then.

**I5 - Low/Medium - "Start over" deletes with one click, and the missed-click workaround can fire it by accident**
`port/launcher/ui/wizard_dialog.cpp:311`, `:322`, `:54`
- **No confirmation:** "Start over (delete the copied files)" on the Cancelled page, and "Start over" on
  the startup Resume page, delete the partial copy with no confirmation. Cancel has one.
- **Stray clicks:** the low-frame-rate workaround counts *any* left-button release that no frame saw
  held as a click on whatever item is hovered on the next frame. Examples:
  - a release left over from double-clicking in the native file picker;
  - the end of a drag that began on the window title bar;
  - a press made outside the item.
- Hours of copying can be lost to a stray click. The files can be recovered from the ISO, but that is
  slow.
- **Fix:**
  - Put a confirmation step on both Start over buttons, as Cancel has.
  - Only take a missed click if the cursor was already over the same item on the previous frame. Or
    record the item that was hovered at the time of the button-down event.

**I6 - Low - during a verify, "Start over" forgets the install instead of deleting files**
`port/launcher/core/wizard_model.cpp:287-295`
- When a verify (`BeginVerify`, choice kUseFolder or kUseImage) is cancelled, the page offers "Start over
  (delete the copied files)".
- Because the choice isn't kCopy, nothing is deleted, but `install.toml` *is* removed. The player has to
  go through the whole wizard again although the install is fine.
- **Fix:** on a cancelled verify, offer only "Resume" and "Back to the game", and leave `install.toml`
  alone.

**I7 - Low - long paths on Windows**
`port/launcher/core/file_io.cpp:26`
- `_wfopen` and the `std::filesystem` calls run without `\\?\` prefixes or a `longPathAware` manifest.
  Neither exists in the SDK or the port.
- An install folder of roughly 200 characters or more, plus a 39-character game path plus `.partial`,
  goes past MAX_PATH.
- It fails cleanly, as "Couldn't create ..." with Retry, but the design note "Path limits are no concern"
  is only true for short targets.
- **Fix:** add `longPathAware` to the exe manifest, or refuse targets longer than about 200 characters on
  the Options page with a clear message.

**I8 - Low - a data race on `report_.resumed`**
`port/launcher/core/install_job.cpp:310`
- The worker thread writes `report_.resumed` without `mutex_`, while the UI thread's `Report()` reads it
  under the lock. That is technically undefined behaviour, though harmless in practice.
- **Fix:** take the lock there.

**I9 - Low / info - the design and the code disagree**
- **The startup check ignores the manifest ID.** `CheckInstall` (`install_state.cpp:159`) accepts a
  marker from any manifest ID, whereas the design says the marker "names the current manifest ID". The
  code fails in the harmless direction (no forced reinstall when the manifest changes), which I think
  is right. Update the design note.
- **The journal is a different format.** It is an append log, `.eatlead-install.log`, not the design's
  atomically rewritten `.json`. That's fine, but the design section still describes the old one.

### Verdict: feature/installer - **merge after fixes**
- **Required before merging:**
  - I1: copy only manifest files, sanitise names, and confine every path to the target.
  - I2: work out the space needed from the files actually present, and default the target to the
    existing install.
  - I3: tests that go red when the space and marker guards are mutated.
  - I4: take out the no-op updater settings and the tick box, or merge them together with the updater.
  - I5: add confirmations.
- **Can follow later:** I6 to I9.
- The core design is sound: the manifest gate, the order (`.partial` → rename → journal, then
  `default.xex` last, then the marker), never writing into the source, and the wizard model kept
  testable.

---

## Mutation log (all restored)

| Branch | Mutation | Result |
|-|-|-|
| skips | SkippableGate forces the gate whenever enabled (drops `kSkipPending`) | **SURVIVED** (the authors' suite, 12/12) |
| installer | `InstallJob::Run` space check changed to `if (false)` | **SURVIVED** (28/28) |
| installer | `CanStart()` ignores `Space().enough` | **SURVIVED** (28/28) |
| installer | marker not removed when a copy starts | **SURVIVED** (28/28) |
| installer | target-inside-source guard changed to `false` | KILLED (`wizard_never_installs_into_a_folder_with_other_files`) |

- **Scripts:** `mut_skips.sh` and `mut_inst.py` in this review session's scratchpad,
  `/tmp/claude-1000/-srv-apps-matt-hazard/3e6520bb-f599-430e-9fc6-e36cd30233c8/scratchpad/`.
- **Skips worktree afterwards:** clean, and the Release binary was rebuilt from the restored source.
- **Installer:** only the scratch export was ever changed. The worktree in use was never touched.

---

## Hardware check: feature/skips at 2fb9bd2 (2026-12-07 22:10, Dan's PC, run by matt-hazard-fps)

**Result: PASS on every point, with one UI finding (the pause-menu prompt is hidden under the achievement toast).**

### Setup
- **Build:** `git archive 2fb9bd2 port` → `D:\matt-hazard\wt-skips-port`. Its own build folder, built against the depth-bias SDK
  (`rexglue_DIR = D:/matt-hazard/wt-sdk-depthbias/...`). Configure and build exit 0, 0 warnings. The log has no `unknown setting` warning,
  so the `depth_bias_shader_offset` flag was accepted.
- **Shipping defaults** (depthbias.md):
  - `render_target_path=rtv`, `depth_bias_shader_offset=true`
  - 2x2 scale, `anisotropic_override=5`, render-to-texture limit 128
  - `eatlead.fps=60`
  - `skip_intro` and `always_skippable_cutscenes` at their defaults (on)
- **Input:** synthetic pad presses through `eatlead_debug.pad_script` (in the build). The KBM autoplay harness isn't merged yet.
- **Saves:** a fresh user folder (`run\user-skipcheck-*`). Dan's `run\user` was not used or touched. Continue doesn't work on this port
  (qol-flow.md, Flow c), and New would offer to overwrite his save.
- **PC lock:** taken (`tmp\pc.lock`, created exclusively) and released by `tmp\skipcheck.ps1`. The first attempt found the lock held by matt-hazard-kbm
  and waited. The game was closed afterwards.
- **Logs and screenshots** (desktop capture in the interactive session):
  - `D:\matt-hazard\run\logs\skipcheck-{explore,check}_001.log`
  - `D:\matt-hazard\tmp\skipcheck\*.png`
  - copies on the build box in the matt-hazard-fps scratchpad `hw/`
  - not committed (game footage)

### The cutscene
- **Which one:** the **level-1 opening cutscene**, the letterboxed chapter intro "Hide and Sake" in the warehouse alley. It is not flagged
  skippable (CinematicSkip's skippable byte is 0: `skip_trigger` stays 0 while the gate is reached every frame). It runs about t=31-47.5 s of this script.
- **Not the Sonny Tang cutscene:** reaching it takes real gameplay that the pad script can't do. That scene's check stays open for Dan, or for
  the autoplay harness once it lands.

### Checks (script `5:start,9:a,14:a,19:a,27:a,34:y,37:start,41:y`, run `check`)

| Check | Evidence (log, `skipcheck-check_001.log`) | Screenshot | Result |
|-|-|-|-|
| FMV skip with A (Intro movie) | `t=27.0s press 1000` → 50 ms later `movie Intro returned 2` (2 = skipped) | `1-fmv-prompt`: "A / START  Skip" bottom right | PASS |
| Y without pausing does nothing | `t=34.0s press 8000`: no state change, `skip_trigger 0` | `2-hint-after-y-no-pause`: the cutscene continues, hint "START, then Y  Skip cutscene" shown | PASS |
| START pauses without skipping | `t=37.0s press 0010`: CinematicSkip stops (gate count frozen at 418, the game is paused), no `skipping cinematic` | `3-pause-menu`: the game's Pause Menu (Options / Restart / Quit, B Resume) | PASS |
| Y in the pause menu skips with the game's fast-forward | `t=41.0s press 8000` → `Y in the pause menu` → +0.53 s `pause menu closed` → `skipping cinematic F5824860 (Y)` → `skip started`. Then the world tick runs about 5.5x faster (1639 → 2305 ticks in 2 s, against about 120 per 2 s normally): the muted fast-forward | `4-skipping` (+0.8 s): already at the post-cutscene "It's a Tutorial!" dialog. `5-after-skip`: the same dialog, ready | PASS |
| The gate is never forced without Y | `skip_trigger` 0 on every hook line before the Y request, and 1 after it | – | PASS |

The `explore` run (same build, no Y or START) reached the same cutscene and showed the same FMV skip (`returned 2` after A).

### Finding (UI, low): the pause-menu prompt is hidden by the achievement toast
- The skip prompt is drawn bottom-right, and so is the SDK's achievement toast.
- Pausing for the first time unlocks the game's **"Take 5."** achievement. In `3-pause-menu` the "Y  Skip cutscene" prompt is visible only faintly,
  *behind* the toast.
- The level start also unlocks "It's HAZARD TIME!", which covered the cutscene-start hint in the `explore` run.
- So a first-time player pausing in a cutscene may not see the Y prompt until the toast fades.
- **Suggested fix (not made here):** move the prompt to bottom-centre, or bottom-left, inside the letterbox bar. A one-line position change in
  `SkipPrompt::Draw`. Re-run this check afterwards for the screenshot.

### Not covered
- The Sonny Tang cutscene (needs gameplay to reach).
- A content-skippable cutscene's retail START skip (not reached in this script).
- A real controller: the presses were synthetic, injected at the poll exactly as a pad's would be.

### Follow-up: prompt moved to bottom-centre (re-checked 2026-12-07 22:15, same setup, run `prompt`)
- `SkipPrompt::Draw` now anchors the prompt bottom-centre (`pivot 0.5, 1.0`). The achievement toasts stay bottom-right.
- **Re-check, PASS:**
  - START at t=37: the Pause Menu shows "Y  Skip cutscene" bottom-centre in the letterbox bar, fully clear of the "Take 5." toast
    (screenshot `prompt-1-pause-menu`).
  - Y at t=41: `Y in the pause menu` → +0.53 s `pause menu closed` → `skipping cinematic F5824860 (Y)`, then the post-cutscene
    tutorial dialog (`prompt-3-after-skip`).
  - The Intro FMV was skipped with A again (`returned 2`).
- PC lock taken and released, game closed.
