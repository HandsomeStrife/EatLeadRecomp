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

## Re-review: feature/installer at 8d4c77a (2026-12-07)

**Scope:**
- The fix commit `cab124a` (I1 to I9), on a clean `git archive 8d4c77a` export in this session's
  scratchpad (`inst2/`). The worktree was not touched.
- The commit range also carries the updater (`ad66d7a`, `a36fa8b`) and the playtest wizard
  (`f25463e`). I read those only where the fixes depend on them: I4, and the latched-click code.
- **The updater itself (download, signature, swap, rollback; about 1,500 lines) is not reviewed
  here.**

**Build:** clang-20, Debug. **Result: 61 tests, 0 failures.**

### Each finding

- **I1, security: fixed.**
  - Only manifest files are installed (`install_job.cpp:296`).
  - `IsSafeName` and `IsSafeRelativePath` are enforced at image open, at manifest parse, and in
    `ContainedPath` for every target path.
  - `DeletePartialInstall` no longer replays the journal.
  - **Does the rule block real disc names?** No:
    - All 11,271 manifest paths are hex names with ASCII extensions (`Cinematics/00FDECDAA78FB869.cin`).
    - The longest is 39 characters.
    - The only other content on a disc is `$SystemUpdate/su…` files, and `$` is allowed.
    - The bundled manifest goes through the same parser, so any bad manifest name would already
      fail every test.
- **I2: fixed.**
  - The space needed is now the missing or wrong-size manifest files, plus the largest file as room
    for its `.partial` copy.
  - The largest file is 0.17 GB, so a fresh install is over-asked by only that.
  - For a copy install, the repair target defaults to the existing install's path.
- **I3: fixed.**
  - Free space is injectable, and the tests drive the refusals.
  - The space check now runs before the marker is removed, so a refused repair leaves the install
    recognised.
  - All three guards that survived last time are now killed (C2 and C3 below, plus the authors'
    own mutation of `CanStart`).
- **I4: closed.** The updater now reads the settings and the tick box (`launcher.cpp:127`). That
  moves the risk into unreviewed code (see the verdict).
- **I5: fixed, with a caveat (R3).**
  - "Start over" now opens a Yes/No confirmation.
  - While the confirmation is open, the only buttons are Yes and No. No other control can move the
    page on, so the confirmation can't be left set and fire later.
- **I6: fixed.** A cancelled verify shows "Carry on checking" / "Back to the game". `StartOver`
  with `verifying_` set falls back to `BackToGame`, so `install.toml` is never deleted.
- **I7: fixed.**
  - 200 + 1 + 39 + 8 (`.partial`) = 248, which is under `MAX_PATH`.
  - The 200 limit counts UTF-8 bytes, so for non-ASCII paths it is stricter than it needs to be.
    That is the safe direction.
- **I8: fixed.** The write happens under `mutex_`.
- **I9: fixed.** `notes/installer.md` records the two deliberate differences from the design.

### New findings

**R1. The space check stats about 11,000 files on the UI thread every 2 seconds (Low/Medium).**
- **Where:** `install_job.cpp:120`, called from `wizard_model.cpp:211` and `:233`.
- **What changed:** `BytesStillNeeded` used to read one journal file. It now calls
  `fs::file_size` on every manifest file at the target.
- **When it runs:** whenever `Space()` is called on the Options page and the 2-second cache has
  expired. That happens in `Draw`, on the UI thread.
- **Failure scenario:**
  - A repair onto a spinning disk, or onto a drive that Defender scans.
  - The first pass is a cold scan of 11,000 file entries. That can take seconds, and the launcher
    freezes on the Options page.
  - Later passes are warm but still cost tens to hundreds of milliseconds, every 2 seconds, in a UI
    that already runs at about 10 frames a second.
- **Not measured:** I had no access to Windows for this review (Dan's PC is out of bounds).
- **Fix, either:**
  - compute the space check only when the target or choice changes, not on a timer; or
  - compute it on the probe's background thread and show "Checking space…" until it is ready.

**R2. One odd name anywhere in an image refuses the whole image (Low).**
- **Where:** `game_source.cpp:131`. The name check runs on every directory entry at open,
  including `$SystemUpdate/` entries and files that are not in the manifest. Neither kind is ever
  installed.
- **Failure scenario:**
  - A re-authored or regional dump contains an extra file, for example `aux.dat`.
  - The player gets "the disc image contains a file with an unusable name".
  - Every manifest file in that image may be fine.
- **Likelihood:** low. Real Xbox names are FATX-safe.
- **Fix:**
  - At open, refuse only what breaks the reader: `/`, `\`, `.`, `..`, and control characters.
  - Leave `IsSafeName` to the manifest and to `ContainedPath`. Those already guard every write and
    delete.

**R3. The stray-click rule drops a quick move-and-click (Low, UI, untested).**
- **Where:** `latched_dialog.cpp:90`. A latched click now counts only if
  `HoveredIdPreviousFrame` was the same item.
- **What it gets right:** it does stop "Start over" falling through to "Yes, delete…". The two
  have different IDs, so a latched release on the confirmation frame can't land on "Yes".
- **Failure scenario:**
  - At about 10 frames a second, a player moves onto "Carry on" and clicks within one frame
    (100 ms).
  - The previous frame saw the pointer somewhere else, so the click is lost again. That is the
    exact case the latch was added to catch.
  - The cost is a repeated click, not damage, so this fails in the safe direction.
- **Fix:**
  - Accept the release if the item is hovered now and the pointer moved less than a few pixels
    since the latched release (store the release position in `OnInputEvent`).
  - Or apply the previous-frame rule only to destructive buttons. Either way, test it on the PC.

**R4. "Start over" on a cancelled repair deletes the whole existing install, and the prompt
doesn't say so (Low, wording).**
- **What changed:** after I2, a repair copies into `existing_->game_path`. `DeletePartialInstall`
  then removes every manifest file there.
- **What the prompt says:** "Delete everything copied so far…". That reads as "the last few
  minutes", not "your installed game".
- **Fix:** when the target held a finished install before this run, word it as "Delete the
  installed game in <folder> and start again?"

**R5. Two containment checks survive mutation (Info).**
- `ContainedPath`'s component loop (S4) and the use of `ContainedPath` in `TargetPath` (S8) can
  both be removed with all tests still green.
- Both duplicate `IsSafeRelativePath`, which every test input already fails. That is acceptable
  defence in depth.
- A Windows-only test (`C:x`, `\\?\`, UNC roots) would be the only way to exercise the loop.

### Verdict: feature/installer, fixes `cab124a` - **fixes accepted**

- All nine findings are closed, and every load-bearing guard now has a test that goes red.
- The security fix holds against my own mutations:
  - Every name-rule mutation is killed, and so is the manifest filter.
  - Only the duplicate containment layers survive.
- None of R1 to R5 blocks a merge. R1 is worth doing before players with hard disks reach the
  Options page.
- **The branch as a whole should not merge yet.** At 8d4c77a it also contains the updater: signed
  downloads that replace the running exe. That is security-sensitive and has had no independent
  review. Review it on its own before merging, or merge `cab124a`'s milestone-1 part without it.

### Mutation log, installer re-review (all restored, scratch export only)

| # | Mutation | Result |
|-|-|-|
| S1 | `IsSafeName` allows `:` | KILLED (3 tests) |
| S2 | device-name check removed | KILLED |
| S3 | trailing dot/space allowed | KILLED |
| S4 | `ContainedPath` component loop removed | SURVIVED (duplicate layer, R5) |
| S5 | `ContainedPath` skips `IsSafeRelativePath` | KILLED |
| S6 | image names not checked at open | KILLED |
| S7 | files outside the manifest copied again | KILLED |
| S8 | `TargetPath` bypasses `ContainedPath` | SURVIVED (duplicate layer, R5) |
| S9 | S6 + S7 together | KILLED |
| C1 | `StartOver` ignores the confirmation | KILLED |
| C2 | marker removed before the space check | KILLED |
| C3 | job space check off | KILLED |
| C4 | long-path check off | KILLED |

Script: `mut_inst2.py` in this session's scratchpad.

---

## Re-review: feature/skips at 2fb9bd2 (2026-12-07)

**Scope:**
- The commits `68d3fa1`, `b669117` and `2fb9bd2`: the state machine moved to
  `eatlead_cutscenes_logic.h`, the hooks reworked, `eatlead_pad_inject.cpp` added, and the tests
  committed under `port/tests/`.
- The worktree was clean at 2fb9bd2 before I started. It is clean again now, and Release was
  rebuilt from the restored source (21:57).

### My S1 mutation, re-run

I changed the skippable-gate hook to `if (Enabled())`, rebuilt Release at `-j4`, and ran
`skips_suite.sh D E`:

| Run | Baseline (unmutated) | Gate mutation |
|-|-|-|
| D | 7/7 PASS | **FAIL** "the skippable gate stays shut until Y" (forced on 4 log lines) |
| E | 3/3 PASS | **FAIL** "the skippable gate is never forced without Y" (10 matches) |

**Confirmed: the mutation now goes red in both runs, as the author says.**

- The author's note is right: in this cutscene, START still pauses even with the mutation.
  - The logs show `skippable_gate` frozen at 185 while paused, so CinematicSkip doesn't run then.
  - So my original S1 scenario ("START would skip every cutscene") overstated it for cutscenes that
    pause on START.
  - Checking the gate itself is the right test.
- The same logs show `world_tick` still climbing while paused (969 → 1087 → 1203). So the game
  pauses by the **latched flag**, not a modal loop, at least here. The S4 modal-gap heuristic is
  therefore a fallback that this cutscene never exercises.

### Each finding

- **S1: fixed.**
  - There are 13 unit tests (all pass with clang-20) and headless runs D and E, all committed.
  - I made 15 mutations to the state machine: 11 KILLED. The 4 survivors are in the log below and
    in N3.
- **S2: fixed.**
  - `ExpireTimeouts` runs first in both hooks, so a ClosingMenu that never closed expires in the pad
    poll even in a modal loop.
  - My L2 mutation (the world tick back to the old order) survives, but it is effectively
    equivalent: the pad poll runs every frame and has already expired the state.
- **S3: fixed.** Both hooks call `Reset()` when the setting is off, which clears the state, the
  pending B presses and the hints. L8 is killed.
- **S4: fixed, for the scenario as I reported it.** A hitch with no START press no longer counts as
  a pause (L3 is killed). N1 covers the variant that remains.
- **S5: fixed.**
  - `Readable()` checks that the pages at both ends of `[manager, +0xFC)` are committed and
    readable before `+0xF8` is read. That range also covers the `+0xC4` byte.
  - An index above 1 is logged once.
  - This prevents faults, not junk values: a freed block in the game's own heap is still
    committed. That was the point of S5, so it is acceptable.
- **S6: fixed.** There are no hints while a request is in flight or after this cutscene's skip has
  started (L6 and L7 are killed).
- **S7: fixed.** Run D logs `movie Intro returned 2` after a scripted A press, so the "A / START"
  prompt text is right.
- **The hook move is correct.**
  - `EatleadPadInject` is at `0x820AE72C` and `EatleadCutscenePadPoll` at `0x820AE730`.
  - I checked `eatlead_recomp.8.cpp:1143-1150`: both run right after the `XInputGetState` call
    (`sub_82268C50`).
  - r29 (the state) and r30 (the user) are unchanged until after both hooks, so the cutscene hook
    sees injected presses.

### New findings

**N1. Y pressed during a stall right after START still injects B and forces a skip (Low).**
- **Where:** `eatlead_cutscenes_logic.h:74`, `:133`.
- **What I ran:** a probe against the header, `scratchpad/sk2/probe.cpp`. Both cases reproduce:
  1. **A retail-skippable cutscene:**
     - START starts the retail skip (`OnSkipStarted`).
     - A stall of 500 ms or more follows (fast-forward or streaming).
     - Y pressed during the stall counts as "Y in the pause menu".
     - B is injected twice, then a forced skip goes pending on a cutscene that is already
       skipping.
     - The cause: `skipped_this_cutscene_` only suppresses hints, not the Y request.
  2. **A latched pause:**
     - START resumes the game.
     - A stall follows before the next world tick, so `paused_latched_` is still true.
     - Y pressed in that window closes "the menu" that is already gone, and skips the cutscene.
     - The player never pressed Y in the pause menu.
- **Impact:** a narrow window, and Y does nothing in a cutscene in retail. The main cost is a stray
  B press and an unrequested skip.
- **Fix:**
  - Require `!skipped_this_cutscene_` for the Y request.
  - Track "the pause menu is open" as: a START that opens it, cleared by the next START, B or
    unpause. Accept Y only while that is set, rather than inferring it from `paused_latched_` alone.

**N2. In a modal menu, Y in the first 500 ms after START is silently ignored (Info).**
- Probe H4: Y 330 ms after START leaves the state Idle.
- This only matters if a menu really is modal, and the level-1 cutscene is not (see above).
- No change is needed. Mention it in the notes if the modal path is ever seen on hardware.

**N3. Test gaps from the surviving mutants (Low).**
- **L4, the 500 ms gap requirement removed:** survives, because no test presses START in a cutscene
  that doesn't pause and then presses Y within 250 ms.
- **L9, the B press not cleared when a cutscene ends:** survives, because the end of
  `TestCutsceneEndClears` checks `!forced` in the next cutscene but not `b_polls`. Without the
  `68d3fa1` fix, a B press could carry into the next cutscene, and nothing would catch it.
  - My probe H5 shows the current code is correct: 0 leftover B presses.
  - The fix is to add `Check(g.b_polls == b_before, …)` after the second `Run(3000)`.
- **L2 and L12:** duplicates of pad-poll logic, so equivalent mutants. No action.

**N4. `eatlead_pad_inject.cpp`: debug script robustness (Low).**
- **Crash on a bad script:** `std::stod` on a malformed time (`"x:start"`) throws inside a guest
  hook, so a typo in `--eatlead_debug.pad_script` crashes the game.
  - It is `kDebugOnly`, but runs D and E use it on the Release binary, so it is live in Release.
  - Fix: use `std::from_chars`, and log and skip the entry on failure.
- **Non-atomic pair:** `PressButtons` stores `g_buttons` and `g_polls` as two separate atomics. A
  poll between the two stores can apply the old buttons. The doc comment says "any thread", so
  either make it one packed atomic or document it as game-thread only.
- **Timing dependency:** runs D and E assume fixed seconds from the first poll (a fresh user folder,
  `LEVEL` timings). On a slower box they may fail spuriously, not because of the code. Note that in
  `port/tests/README.md`.

### Verdict: feature/skips - **merge after the hardware check**

- S1 to S7 are all closed. The guard I mutated last time is now caught by two independent headless
  checks, and the state machine has real unit coverage.
- N1 to N4 are Low. They can follow, though the N1 `!skipped_this_cutscene_` guard is a one-line
  change worth taking now.
- **The only gate:** the Windows check already listed. START in the Sonny Tang cutscene must
  still pause, Y must close the menu and skip, and the log must show
  `Y in the pause menu → pause menu closed → skipping cinematic … (Y)`.
- The intro skip is unchanged and still clean.

### Mutation log, skips re-review (all restored)

| Mutation | Result |
|-|-|
| Gate hook `if (Enabled())` (headless D+E) | KILLED (D: gate shut until Y; E: gate never forced without Y) |
| L1 no timeout in the pad poll | KILLED |
| L2 world tick: timeout after the unpause transition | survived (equivalent: the pad poll expires first) |
| L3 gap counts as a pause without START | KILLED |
| L4 START counts without the 500 ms gap | **survived** (N3) |
| L5 Y accepted while not paused | KILLED |
| L6 hints while a request is in flight | KILLED |
| L7 `skipped_this_cutscene_` never set | KILLED |
| L8 pad poll ignores the setting being off | KILLED |
| L9 B not cleared at the cutscene end | **survived** (N3) |
| L10 `ForceSkip` ignores the setting | KILLED |
| L11 `ForceSkip` ignores the request | KILLED |
| L12 tick: pending survives the cutscene end | survived (equivalent: the pad poll clears it) |
| L13 close timeout never fires | KILLED |
| L14 pending timeout never fires | KILLED |
| L15 latched pause ignored | KILLED |

- **Scripts:** `mut_skips2.sh` (headless) and `mut_logic.py` (unit, on a scratch copy of the
  header), plus `sk2/probe.cpp` for N1, N2 and N3. All are in this session's scratchpad.
- **Worktree:** restored (`cmp` identical, `git status` clean at 2fb9bd2), and Release rebuilt.

---

**Updater security review:** see `notes/review-updater.md` (2026-12-07). Verdict: safe to merge, because the updater stays inert until a release key is committed. Fix V1, the write-ahead swap journal, before the first signed release.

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

---

## Re-review 2: feature/installer at 862a870 (2026-12-07)

**Scope:**
- **The fixes:** `e6a7656` (R1 to R4) and `862a870` (V1 to V8).
- **The milestone 2 commits, never reviewed before:**
  - `012315c`: the release script, the Setup script and the docs
  - `6bbd119`: PLAYTEST.md, and quick clicks on "More options"
  - `740df42`: the unsigned dry run
  - `af37134`: logging
  - `e7cae6d`: UI scaling
- **Build:** a clean export at 862a870 in this session's scratchpad (`inst3/`). **73 tests, 0
  failures.** The worktree was not touched.

### R1 to R4: fixed

- **R1:**
  - The target and space check runs on a worker thread (`ComputeTargetStatus` on a snapshot).
  - The UI only reads it through `PeekTargetStatus`. The blocking `CanStart()` runs once, on the
    Install click, and by then the result is normally cached.
  - `DropProbe` waits for the job before releasing the probed source. The `std::async` future
    is declared after `probe_`, so it also blocks in the destructor before `probe_` is freed.
  - No use-after-free path found.
- **R2:** opening an image only refuses names the reader can't handle (`IsReadableName`). Every
  target path still goes through `ContainedPath`, and only manifest files are installed.
- **R3:**
  - `AcceptMissedClick` is a pure function with a test. My X6 mutation is killed.
  - The rule is that a quick click lands on ordinary buttons. Destructive buttons (`DangerButton`,
    which is both "Yes, delete…" buttons) also need the pointer to have rested on them.
  - The other buttons are reversible. Even "Start over" only opens the confirmation.
- **R4:**
  - A cancelled repair's "Start over" now runs `DeleteResumeState`, which removes only the
    `.partial` files and the journal, and says it keeps the game.
  - `repairing_` survives a restart through the pending record.

### V1 to V8: fixed, with one new edge case (Q1)

**The write-ahead order is right.**
- Each step is recorded and synced (`SaveJournal`, then `WriteFileAtomic`: write, `FlushFileBuffers`,
  rename) before either of its moves.
- `Undo` treats "the backup exists" as "the old file left", and it can be re-run from any
  half-done state:
  - a replace or remove whose backup exists: the new file is discarded and the backup goes back;
  - a replace whose backup doesn't exist: the old file never left, so nothing happens;
  - an add: the new file is discarded.
- An interrupted recovery is also safe to re-run. After a discard but before the move back, the
  backup still exists, so the next run moves it back.
- **The power-cut test** cuts after every individual move, recovers, recovers again, and checks for
  a whole 0.1.0. My X1 mutation (journal written after the moves) and X2 (restore without the
  backup check) are both killed.

**Windows durability, by reading:**
- The journal's data is flushed before its rename.
- The rename doesn't use `MOVEFILE_WRITE_THROUGH`. But NTFS logs metadata in order, so after a
  crash the volume shows a prefix of the operations, and the journal step can't be lost while a
  later move survives.
- That ordering isn't promised on FAT32 or exFAT, for example a USB stick install. Passing
  `MOVEFILE_WRITE_THROUGH` for the journal rename would make the guarantee explicit and cheap.
- Directory sync only matters on Linux, where updates aren't built.

**The other V fixes:**
- V2 to V7 each have a test. X3 (the staged-file re-hash) and X5 (the valid-version guard) are
  killed.
- X4 (the second cancel check) survives. It is equivalent: it runs right after the first check,
  with nothing between them that can change `cancel`.
- V3: checks turned off means no cached offer. V8: the notes match the code.

**Q1. Low/Medium: recovery can replace a good file with a stale backup.**
- **Where:** `ApplyStaged` clears the backup folder with `RemoveQuietly`, which ignores errors,
  then starts the swap.
- **When:** a file of the previous update's backup survives the cleanup, for example because a
  virus scanner has the old exe open. If the power then goes after that file's step is journaled
  but before its first move, the backup's presence reads as "the old file left".
- **What I ran:** a probe in the scratch export (since removed). Recovery reports `kRecovered`,
  and `eatlead.exe` became the stale `exe 0.0.9`. The good 0.1.0 went to `discard`, which the next
  start deletes. **So yes, recovery can delete a good file**, though only under that double
  condition.
- **Fix:** after the cleanup, refuse to start the swap unless `.update/backup` is gone ("can't clear
  the previous backup; close other programs and try again"). Add a test with a backup file that
  can't be removed.

**Q2. Low, residual: the exe itself has a two-rename window.**
- A power cut between `Move(eatlead.exe → backup)` and `Move(staged → eatlead.exe)` leaves no
  `eatlead.exe`. The journal is correct, but nothing can start to read it, because the launcher is
  that exe.
- The V1 test calls `FinishPending` in-process, so it can't show this.
- The window is two renames, so it's acceptable. But "Version X didn't install, run
  EatLeadSetup.exe to repair it" is the only way out. Say so in PLAYTEST.md.
- To narrow it, the exe could be swapped last, and with `ReplaceFileW`.

### The release script and Setup (`012315c`, `740df42`)

**What can be published:**
- **Staging is an allowlist:** `eatlead.exe`, the `*.dll` files of the Release folder,
  `gamecontrollerdb.txt`, the app-local CRT, LICENSE, notices and README.
- **PDBs** go to `private\`. Map files and generated C++ are never copied.
- **The release-only audit:** `eatlead-disc-tool audit-stage` runs over the stage and refuses game
  data or debug files.
- **The import check:** every DLL that is needed is either shipped or part of Windows.
- **Uploads are an allowlist** of six named files. `private\` is never uploaded.
- **Setup** packs only `{#StageDir}\*`.
- **No XEX bytes are embedded:** the exe's `kPPCImageConfig` holds addresses and sizes only, and the
  image is loaded from the player's disc at runtime.
- **What the exe does contain** is the recompiled game code. That is the inherent model of a
  recompiled port, like Unleashed Recompiled, and it's Dan's decision rather than a script defect.
  It is the one thing the audit can't, and isn't meant to, catch.

**The signing key:**
- It's read from `EATLEAD_MINISIGN_KEY` or `%USERPROFILE%\.minisign\minisign.key`. Both are outside
  the repo, and minisign prompts for the password.
- Nothing copies or uploads the key.
- There are no CI workflows or secrets.
- The committed `tests/vectors/minisign/test.pub` and the keys in `tests/signing.h` are test keys
  derived from a seed, not the release key.
- `-Publish` refuses `-AllowUnsigned`, and it checks that both `.minisig` files exist before
  uploading.

**Q3. Medium: `release/out/` isn't gitignored, and neither are `*.key`, `*.pdb` or `*.map`.**
- `.gitignore` covers `port/out/`, but the release script writes to `release/out/<version>/`:
  - `private\*.pdb`, with full source paths and the symbols of the recompiled game code
  - the Setup exe and the zip
  - the signatures
- So a single `git add -A`, or the IDE's "stage all", commits PDBs and binaries built from the
  game, which breaks the repo's own rule against sharing derived material.
- The secret key's default location is outside the repo. But nothing stops one named
  `minisign.key` from being committed if someone follows a generic minisign guide inside
  `release\`.
- **Fix:** add `release/out/`, `*.key`, `*.pdb`, `*.map` and `*.minisig` (except the test vectors)
  to `.gitignore`.

**Q4. Medium: uninstalling can `DelTree` a folder that holds more than the game.**
- **Where:** `setup.iss` (`CurUninstallStepChanged`). If `install.toml` says `kind = copy` and the
  folder has the marker, a "Yes" to "Also delete the installed game files (about 6 GB)?" runs
  `DelTree(GamePath)`, which deletes everything under it.
- **Scenario:**
  1. A player installs into an empty `D:\Games`, which the wizard accepts.
  2. Later they put other games in `D:\Games\…`.
  3. On uninstall, a "Yes" deletes all of `D:\Games`.
- The launcher itself takes the opposite view: `DeletePartialInstall` says "Never anything else, so
  a folder the player chose keeps their files". The two halves disagree.
- **Fix:** have the uninstaller run `eatlead.exe --delete-game-files` before the files go
  (`usUninstall`). That reuses the manifest-only `DeletePartialInstall`. Or ship the manifest's
  file list with Setup and delete only those files and the folders left empty. At least make the
  prompt name the folder and say "everything in it".

**Q5. Low: the publish step rebuilds the artifacts that were tested.**
- `-SkipBuild -Publish` restages, re-zips, re-runs Inno Setup and re-signs. The uploaded
  `EatLeadSetup.exe` is a new build of the same inputs, not the file that was tested.
- Nothing checks that the exe in `port\out\build\release` was built for this `-Version`. A
  `-SkipBuild` run with another version would publish an exe whose `EATLEAD_VERSION` doesn't
  match `update.toml`. Installed copies would then be offered the "new" version forever, because
  the exe still reports the old one.
- **Fix:**
  - With `-Publish`, upload the existing `out\<version>` files, and verify their `.minisig` and
    `SHA256SUMS` instead of rebuilding.
  - Check the exe's embedded version, for example with a `--version` flag or the disc tool reading
    a version resource.

**Q6. Low (latent): `Compress-Archive` on Windows PowerShell 5.1 writes `\` in zip entry names.**
- The stage is flat today, so nothing is affected yet.
- The first release with a subfolder (`new\helper.dll`) would fail every update with "missing from
  the package", because the updater matches entries exactly against the `/`-separated manifest
  paths.
- **Fix:** build the zip with `System.IO.Compression` and `/` names, or with `tar.exe -a -c`. Add
  a check to the disc tool's `make-update`.

**Q7. Info:**
- **Files left behind:** files added by an update aren't in Inno Setup's uninstall log, so they are
  left in `{app}` after an uninstall. An `[UninstallDelete]` of `{app}\*.dll` would cover the
  usual case.
- **Downgrades:** running an older `EatLeadSetup.exe` over an updated install downgrades it
  (`ignoreversion`). The updater then offers the newer version again, which is acceptable.
- **The UI scale** (`e7cae6d`) scales the bitmap font up to 3x. It's readable at 4K but soft. A
  font loaded at the scaled pixel size would be crisp.
- **The logging** (`af37134`) writes the GPU names, driver versions, OS and CPU. There's nothing
  personal in it.

### Mutation log, re-review 2 (scratch export only, all restored)

| # | Mutation | Result |
|-|-|-|
| X1 | swap journal written after the moves (not write-ahead) | KILLED |
| X2 | `Undo` restores without checking the backup exists | KILLED |
| X3 | staged file not re-hashed before placing | KILLED |
| X4 | second cancel check removed | SURVIVED (equivalent: duplicate of the first check) |
| X5 | no valid-version guard | KILLED |
| X6 | destructive missed click doesn't need the pointer to have rested | KILLED |
| probe | stale backup, then a power cut after journaling | **reproduces Q1** |

### Verdict: feature/installer at 862a870 - **merge after Q1, Q3 and Q4**

- The R and V fixes hold up, and the swap journal rewrite is sound and well tested.
- **Q1** is a one-check fix with a test.
- **Q3** is a `.gitignore` change, and it should land before the first real release run.
- **Q4** has to be fixed before any playtester can uninstall. It is the only path in the branch
  that can delete a player's unrelated files.
- Q5 and Q6 belong in the release script before the first non-playtest release.
- After the Q4 fix, review the uninstall path again: it's a destructive operation, and as before,
  fixes have been the riskiest changes in this branch.

---

## Re-review 3: feature/installer at f1d98f7 (PR #2, 2026-12-07)

**Scope:**
- `c089f10`: Q4 and Q7, uninstall
- `f11c59f`: Q1, the old-backup guard
- `10408fa`: Q3, Q5 and Q6, the release script
- `8f72b3d`: docs and screenshots
- `f1d98f7`: the Windows file picker

**Build:** a clean export at f1d98f7 in this session's scratchpad (`inst4/`). **76 tests, 0
failures.** The worktree was not touched.

### Each finding

- **Q1: fixed.**
  - `ApplyStaged` refuses to start (before writing any journal) while `.update/backup` still
    exists, with a clear message.
  - The test uses a backup that can't be removed, and checks that nothing is journaled and the old
    version stays whole.
  - My mutation of the guard is killed.
- **Q3: fixed.**
  - `.gitignore` covers `release/out/`, `*.key`, `minisign.key`, `*.pdb`, `*.map` and
    `*.minisig`. The test vectors are allowed back in.
  - `release.ps1` also refuses to run if `git ls-files` finds any of these tracked.
  - `release/minisign.pub` stays committable, as it must.
- **Q4: fixed.**
  - The uninstaller no longer deletes any folder. On a "Yes" it runs
    `eatlead.exe --delete-game-files` at `usUninstall`, while the exe is still there. That calls
    `DeleteInstalledGame`.
  - `DeleteInstalledGame` acts only on a `kind = copy` record whose folder has our marker or
    journal, and removes only manifest files, `.partial` files, the journal, the marker and folders
    left empty.
  - The test places decoys beside and among the game files, and checks a player's own folder or
    image is never touched.
  - My U1, U2 and U3 mutations (ignore the kind, ignore the marker, delete the whole folder) are
    all killed.
  - On Dan's PC, the same command removed 11,266 files and kept all 3 decoys.
- **Q5: fixed.**
  - `-Publish` never rebuilds.
  - It re-hashes every file against the signed `SHA256SUMS` and verifies both signatures.
  - It checks that `update.toml` is for `-Version`, that the staged exe reports that version
    (`exe-version`, from an embedded `EATLEAD_VERSION=` marker that a volatile read keeps), and
    that the exe's hash is the one listed in `update.toml`.
  - A normal build also refuses a stale `-SkipBuild` exe.
- **Q6: fixed.**
  - The zip is built with `System.IO.Compression` using `/` names.
  - `make-update` now refuses a package with a `\` entry, or with a manifest path that isn't an
    exact entry name.
- **Q7: mostly fixed.** `[UninstallDelete]` removes `{app}\*.dll` and `eatlead.exe`. It isn't
    recursive, so a program file an update adds **in a subfolder** would still be left behind
    (Q11).

### The uninstall file list: your questions

- **What if `install.toml` is missing or damaged?** Nothing is deleted:
  - `InstallRecord::Load` fails, so `DeleteInstalledGame` returns "no install record".
  - When the file is missing, Setup doesn't even ask.
  - When it is damaged but still readable line by line, Setup's simpler parser can still find
    `kind = copy` and ask. The exe then refuses, and the result code and the stderr line are thrown
    away, so the player was told files would be deleted and nothing happens, silently (Q9).
  - Either way it fails safe: files are left, never wrongly removed.
- **What if an update added files?** Updates never add game files: only manifest files are game
  files, and `IsAllowedUpdatePath` keeps updates out of `game/`. Program files an update added are
  Q7's job (above).
- **Can it leave the game half-removed?** Only if `--delete-game-files` is killed partway through.
  - Files go first. The journal, the marker and then `install.toml` go last.
  - So an interrupted run leaves a marked folder with a record pointing at it. A later reinstall
    sees an incomplete install and offers to repair it.
  - Nothing ends up unrecognisable, and the player's other files are never touched.
  - **One leftover:** `DeletePartialInstall` never removes the install root itself. With the
    default `{app}\game`, an empty `game` folder stays behind, and so does the empty program
    folder (`RemoveDir({app})` fails because `game` is inside it). Cosmetic (Q10).

### The new file picker (`f1d98f7`)

**Sound as far as it goes:**
- `IFileOpenDialog` runs on its own STA thread (`CoInitializeEx` per thread, released at the end),
  unowned, and pumps its own messages.
- The wizard keeps calling `RunFrame`, so the original deadlock can't happen.
- `promise` and `last_folder` are captured by value or shared, so nothing dangles if the main
  thread leaves first.
- Closing the window doesn't wait for the picker.
- Verified on the PC: click → dialog → real ISO → the Ready page.

**Two new problems come from the picker no longer being modal:**

**Q8. Low/Medium: the wizard stays live while the picker is open, and a late result can land on
the wrong page.**
- The inner loop throws away new pick requests, but every other button works while the dialog is
  open. That includes Install, Back, Quit, "Use this file" and a typed path.
- `ApplyPick` then applies the result whenever the picker closes:
  - `PickSource` is page-guarded (Welcome or Resume only), so that path is safe.
  - **`SetTargetChoice` isn't guarded at all.**
- **Scenario:**
  1. The player clicks "Change where it goes…".
  2. The picker opens behind the window, or they ignore it, and they click **Install**.
  3. Later they pick a folder, and the target changes in the middle of the copy.
  4. A later Cancel then "Start over", or "Try again", uses the *new* folder:
     - `DeletePartialInstall` runs where nothing was copied.
     - The resume starts a second copy.
     - The first, 6 GB partial copy is left orphaned.
  - Only manifest files are ever deleted, so no foreign data is lost. But the install state goes
    inconsistent.
- **Also:** Quit and "finished" aren't checked inside the picker loop. A Quit clicked while a
  picker is open, or hidden, does nothing until the picker closes.
- **Fix:**
  - While a picker is open, draw the wizard with input disabled, and a line such as "A file window
    is open. Choose a file there, or close it." with a "Show it" button that calls
    `SetForegroundWindow` on the dialog.
  - Guard `SetTargetChoice` to the Options page.
  - Check `Quit()` and `Finished()` in the inner loop.

**Q8b. Info: an unowned dialog can open behind the game window.**
- The player then sees a wizard that ignores "Find my game file…", which looks like the old hang.
- The disabled-wizard notice in Q8's fix would cover this.

**The cause of the original hang is still unknown.**
- Owned by the game window, `Show` never returned. Unowned, it works.
- The fresh-install notes also report that after the hung picker process was killed, new message
  boxes in that desktop session stopped appearing: the uninstaller's prompts and Setup's "Exit
  Setup".
- That points to something wrong at the level of the desktop session or the window's thread, not
  to the dialog itself.
- **It isn't a defect of this commit.** But:
  - **Re-run the GUI uninstall after a reboot,** prompts included. The Q4 prompt and the
    `Exec(--delete-game-files)` call from Inno have never run end to end: the PC test ran the
    command by hand, then uninstalled with `/VERYSILENT`, which skips the prompt and keeps the
    game files.
  - If prompts vanish again, the SDK window's thread state is the next place to look. The KBM and
    flow branches add more SDK-window interaction.

### Other findings

**Q9. Low: a refused `--delete-game-files` is silent.**
- `Exec`'s `ResultCode` is ignored, and the reason goes to stderr in a hidden window.
- **Fix:** return a non-zero exit code when nothing was deleted, and have Setup show "The game files
  in <folder> were left in place: <reason>".

**Q10. Info: empty folders are left behind.**
- The empty install root (`{app}\game`) stays, and so does the program folder because of it.
- **Fix:** have `DeleteInstalledGame` remove the root when it's empty after deleting.

**Q11. Info:** Q7's `*.dll` cleanup isn't recursive (see Q7 above).

**Screenshots (`8f72b3d`):** launcher and Setup UI only, with no game imagery, and the username is
redacted in the install path.

### Mutation log, re-review 3 (scratch export only, all restored)

| # | Mutation | Result |
|-|-|-|
| U1 | uninstall ignores `kind` (deletes for a player's folder or image) | KILLED |
| U2 | uninstall ignores the marker or journal | KILLED |
| U3 | uninstall deletes the whole folder | KILLED |
| Q1 | swap starts while an old backup exists | KILLED |

### Verdict: feature/installer at f1d98f7 - **merge after Q8**

- Q1, Q3, Q4, Q5 and Q6 are closed, with tests that catch their mutations. Q7 is closed for the
  usual case.
- The uninstall file list fails safe in every case I could construct: missing record, damaged
  record, foreign folder, interrupted run.
- **Q8:** disable the wizard while a picker is open, and guard `SetTargetChoice`. The picker fix
  traded a hang for a non-modal window, and that opens state races the modal design never had.
- **Before playtesters uninstall:** run the full GUI uninstall once on a freshly rebooted PC, with
  the prompts, and fix Q9 so a refusal is visible.

---

## Re-review 4: Q8 at 1bab05a (2026-12-08)

**Scope:** `1bab05a`, "the wizard is modal while a file picker is open; drop stale picks".

**Build:** the clean export in `inst4/`, refreshed to 1bab05a. **78 tests, 0 failures.**

### Q8: closed

- **The model:**
  - `SetTargetChoice` now only works on the Options page.
  - A picker result carries a `PickToken` (the page, plus a count of every page change), so a
    result is dropped if the wizard has moved on, **or has gone round and come back to the same
    page**. Every page assignment now goes through `SetPage`, so the count can't be bypassed.
  - My mutations of both guards are killed: T1, the token ignores the change count
    (`review_q8_picks_apply_only_where_they_were_opened`), and T2, `SetTargetChoice` works on any
    page (`review_q8_a_late_target_pick_cant_move_an_install`).
- **The UI:**
  - While a pick is open, the page is drawn inside `BeginDisabled`, and missed clicks and latched
    Enter are blocked.
  - A dropped file waits until the pick ends.
  - A notice offers "Show it" (restores the dialog and brings it forward) and "Close it"
    (`WM_CLOSE` to the dialog, which cancels it).
- **Leaving:**
  - Closing the window, Quit, or the model finishing all post `WM_CLOSE` and leave without
    waiting.
  - The detached thread owns its `PickerThread` through a `shared_ptr`, so nothing dangles.
- **The normal path clears the modal state:**
  - Choose, or cancel, or "Close it", and the future becomes ready.
  - Then `ApplyPick` runs, and its `std::exchange` always clears `open_pick_`, even for an empty
    path or a dropped pick.
- **If the picker thread throws:** the exception leaves a `std::thread` function, which calls
  `std::terminate`. That's a crash, not a stuck state.

### New finding

**Q12. Low/Medium: if the picker never shows a window, the wizard is stuck with no way out except
closing the window.**
- This is exactly the original bug's failure mode: owned by the game window, `Show` never returned
  **and no dialog appeared**. The cause is still unknown (re-review 3).
- **If anything like it recurs:**
  - `PickerWindow()` finds no visible window on that thread, so "Close it" and "Show it" silently
    do nothing.
  - The future never becomes ready.
  - **Quit is disabled too:** `DrawFooter()` (the Quit link) is drawn inside the
    `BeginDisabled(picking)` block.
  - The player sees a greyed-out wizard whose two live buttons do nothing. Only closing the game
    window gets out.
- This is a guard that blocks the normal path in the one case it was written for.
- **Fix:**
  - Leave the footer's Quit enabled while picking. The inner loop already handles `Quit()`.
  - Make "Close it" abandon the pick when there is no picker window: clear `open_pick_` and stop
    waiting on the future.
    - A late result is then dropped by the existing rule (`ApplyPick` sees no open pick).
    - The detached thread still owns its shared state.
  - Optionally, after about 5 s with no picker window, show "The file window didn't open. Type or
    paste the path instead" and abandon the pick automatically.

### Verdict: Q8 - **closed; merge after Q12**

- The stale-pick rules are right and tested, and the modal state clears on every path where the
  picker actually runs.
- Q12 is small: re-enable Quit, and let "Close it" abandon a pick that never opened. It keeps the
  modal guard from turning a picker failure into a dead wizard.
- **Pending:** a quick check of the conflict resolutions once the author merges main into the
  branch, when you tell me.

---

## Final check: feature/installer at a7619eb (2026-12-08)

### (a) The merge of origin/main, `1918d20`

**Nothing of main's was dropped.**
- I compared the merge with its main parent (`c750ddc`), leaving out the installer's own areas
  (`port/launcher`, `release`, `docs`, `notes/installer.md`).
- Only seven files differ, and all of them only **add** to main:
  - `.gitignore`: the release and secret patterns
  - `CHANGELOG.md`, `LICENSE`, and the disc manifest under `port/data/`
  - `port/CMakeLists.txt`: `add_subdirectory(launcher)`
  - `README.md`: the PLAYTEST.md link
  - `port/src/main.cpp`
- **The only lines removed anywhere:**
  - the old "a guide will be added in PLAYTEST.md" README sentence, replaced by the link;
  - `REX_TITLE_APP(EatleadApp)`, now `REX_TITLE_APP_MAIN(EatleadApp, eatlead::launcher::Main)`.

**`main.cpp` is a correct union:**
- **OnConfigure** keeps, in order:
  - main's built-in graphics defaults (`kTitleSettingDefaults` at the title layer)
  - the quit, cutscenes, pad_inject, game_state and focus-debug registrations
  - `focus::OnConfigure` (mute default)
  - then `launcher::Configure`
  - then `eatlead::Settings()`
- **OnInit** keeps the check that every default names a registered setting, and the cutscene,
  load-wait and focus installs.
- `launcher::Main` calls `app.Init`, so all of that still runs. The headless suites pass
  `--title.game_root` on the command line, so they take the launcher's dev-mode path and skip the
  wizard.

**Checked at runtime:**
- Built a7619eb from the fresh clone (the submodule SDK at `65a50da`) at -j2.
- Booted it headless with the null driver and `--title.game_root`:
  - **no "built-in defaults name settings…" error**
  - main's intro skip ran ("skipped movie Legal / D3_Logo / VCS_VE_Logo")
  - a clean exit on SIGINT
- `notes/installer.md` (the branch's V8 version) and the merged `.gitignore` are as described.

### (b) Q12 at `a7619eb`: closed, and not a new trap

- **The rules live in `core/pick_wait`, with no ImGui, and are tested:**
  - Quit is drawn **outside** the disabled block, and the waiting loop honours it.
  - "Close it" always ends the wait (`PickWait::Close` resets it), and sends `WM_CLOSE` too when
    a picker window exists.
  - After 5 s with no picker window, the notice offers the path box, and a typed path ends the
    wait (`Abandon`).
  - Once the wait is ended, the picker's late result is dropped, because `Finish` returns no
    token.
- **On Windows,** the waiting loop leaves as soon as `ObservePicker` reports the wait has ended.
  The detached picker thread is left to finish on its own, holding its own shared state.
- **The edge cases resolve safely:**
  - A picker that returns in the same frame as "Close it" has its result dropped.
  - A slow picker whose window appears after the 5 s hides the help again, and "Show it" comes
    back.
  - A second pick gets its own thread and window lookup.
  - "Report a problem" waits for the picker; Quit doesn't.
- **The leftover is cosmetic:** an abandoned picker that does eventually appear can still be used,
  and its choice is silently ignored. The player can always pick again.
- **Tests:** 79 tests, 0 failures. My W1 ("Close" keeps waiting), W2 (no path box after the grace
  period) and W3 (`Finish` ignores an abandoned pick) are all killed by
  `review_q12_a_picker_without_a_window_never_traps_the_player`.

### Verdict: feature/installer (PR #2) at a7619eb - **merge**

- The merge kept everything of main's, the built-in defaults still register (checked at runtime),
  and Q12 closes the last trap with tested rules.
- **Still on the PC list, not merge blockers:**
  - the full GUI uninstall after a reboot, with its prompts;
  - making a refused `--delete-game-files` visible (Q9).

# Review: PR #11, fix/updater-windows-tests at eef16f4 (2026-12-08)

**Scope:**
- `test::PinnedFile`
- per-test exception isolation in `test_main.cpp`
- the q1 and mid-swap tests moved onto the pin
- the `nul` test listing the folder instead
- notes

**Method:**
- `git diff` main...eef16f4 changes only `port/launcher/tests/*` and `notes/installer.md`, so **no updater code changed.**
- Built the launcher tests from a scratch export (clang-20, Debug): 79/79 pass.
- Ran 5 mutations plus two follow-ups. All restored, export deleted.
- Dan's PC not touched.

## The pin can't pass vacuously
- **Linux:** the pin makes the folder read-only, then *proves* it held: creating a probe file in the folder must fail, and the file must
  still exist.
  - So root, or a filesystem that ignores permissions, gives `Pinned() == false`, and both tests `CHECK(pin.Pinned())`. That fails loudly,
    never passes silently.
  - M3 (the pin does nothing) and M4 (no permission change and no probe, reported as pinned) turn the mid-swap test red.
- **Windows:** a handle opened with `FILE_SHARE_READ` only, so without `FILE_SHARE_DELETE`.
  - Delete and rename both need DELETE access, which that share mode refuses. That includes the MSVC STL's POSIX-semantics `remove`, which
    still opens the file with DELETE first.
  - So a successful open is a real pin. I couldn't run this here. The author reports 79/79 on Dan's PC.
- **The mid-swap test** now also checks that the pinned `new/helper.dll` comes back byte-identical, which proves the undo really ran.

## Mutation log

| # | Mutation | Result |
|-|-|-|
| M1 | "backup still there" refusal removed | KILLED, but the run segfaults (see W1) |
| M2 | mid-swap abort skips the undo | KILLED (mid-swap test, clean summary) |
| M3 | Linux pin does nothing | KILLED (mid-swap, 5 failures when run alone) |
| M4 | pin claims success without pinning | KILLED |
| M5 | a test throws | KILLED: reported as that test's failure, and the run continues to its summary |
| W1a | q1's refusal message changed from "backup" to "xyzzy" | **survived**: the message check never runs |

## Findings

**W1. Medium (test quality): five checks of error messages are inverted.**
- The pattern `CHECK(!x || x.error().find(...))` appears at `test_updater.cpp` lines 277, 400, 416, 512 and 592. It's older than this PR.
- **When the test passes**, `!x` is true, so the message is never checked. W1a proves it: q1 still passes with "backup" removed from the
  message.
- **When the guard regresses**, `x` holds a value and `.error()` is undefined behaviour. In M1 it **segfaulted**, so the run ended with no
  summary, which is exactly what this PR's exception isolation was meant to prevent. A crash isn't an exception.
- **Fix:** `CHECK(!x.has_value() && x.error().find(...) != npos)`, or `if (!x) CHECK(...)` after the existing `CHECK(!x.has_value())`.
  Then rerun W1a.

**W2. Low: the "C:version.dll" listing check is empty on Windows.**
- On Windows, `target / "C:version.dll"` is a drive-relative path. A stray write would land in drive C's current folder, not in `target`,
  and could create a stream on a file named `C`.
- So `!names(target).contains("C:version.dll")` can't see the bad case there. It's still meaningful on Linux.
- **Fix:** also check `!names(target).contains("C")`, and that nothing new appeared in the test's working directory.

## Verdict: PR #11 - **merge after W1**
- No updater code changed. The pin is proven on Linux, so it can't pass vacuously, and it's sound on Windows.
- The exception isolation works.
- W1 is a small edit, but without it the updater's error-message checks prove nothing and a regression can crash the run. W2 can follow.

# Review: PR #13, fix/uninstall-refused-visible at b50541a (2026-12-08)

**Scope:** `b50541a`:
- `DeleteOutcome` exit codes 0/10/11/12/13
- `DeletePartialInstall` counts what's left
- `install.toml` kept on a partial delete
- the `setup.iss` message
- 2 new tests

**Method:**
- Read every changed line.
- Built the launcher tests from a scratch export (clang-20): 81/81 pass.
- Added two throwaway probe tests (below) in the export only. The export was deleted afterwards.
- Dan's PC not touched.

## No path deletes more than before
- `DeletePartialInstall` removes exactly the same paths as before: the manifest files and their `.partial`s (only inside the target), the
  journal, the marker, then empty folders.
- The new lambda only *counts* what is still there afterwards.
- The one behaviour change deletes **less**: `install.toml` is kept when files are left.
- The refusals (no record, not a copy, not our install) return before any delete, as before.

## Every Inno Setup path after YES shows a message
- After the YES, `Exec` either:
  - fails to start: message with `SysErrorMessage`
  - returns 10, 11, 12 or 13: a message for each
  - returns anything else non-zero, a crash code included: "error N"
  - returns 0: no message, correctly
- `--delete-game-files` is handled before `app.Init` and before the update check, so no other start-up code can produce an exit code.
- Paths where the player was **never asked** (silent uninstall, `kind` isn't copy, no `game_path`, no exe) show nothing, which is right:
  nothing was promised.

## Findings

**U1. Medium: a file the program can't inspect counts as deleted, so the result is silent again.**
- `fs::exists(fs::symlink_status(path, ec))` is false when `symlink_status` itself fails. So "can't tell" counts as "gone".
- **Probe:** an install whose `Maps` folder has no permissions. The result was **exit 0, left 0, `install.toml` deleted**, while
  `Maps/A.map` was still there.
- The player said yes to deleting the files, sees no message, and the files stay. That's exactly what this PR is meant to stop.
- On Windows, the same happens with a folder whose ACL refuses access.
- **Fix:** count it as left unless the error says the file doesn't exist:
  `const auto st = fs::symlink_status(path, ec); if (ec ? ec != std::errc::no_such_file_or_directory : fs::exists(st)) ++left;`
- Add the probe as a test. It needs a non-root run, with a probe like `PinnedFile`'s.

**U2. Low/Medium: after a partial delete, a retry is refused.**
- The marker and journal are removed even when game files remain. A second `--delete-game-files` then finds a record but no marker, and
  returns 12 ("doesn't look like one the game installed").
- **Probe:** a partial delete, then the blocking program lets go, then a retry. The retry returned 12, not 0.
- Keeping `install.toml` was meant to let the game find its leftovers, but nothing can delete them through the game any more.
- **Fix:** remove the marker and journal last, and only when `left == 0`. Otherwise keep the marker. Add a test for the retry.

**U3. Info:**
- The "they are still in" text is right for codes 12 and 13.
- For 11 (the player's own folder or image), the closing advice "You can delete them yourself" may push a player to delete their own
  extracted copy. That code can't be reached from `setup.iss`, which asks only when `kind` is copy. A softer line would still be better.

## Verdict: PR #13 - **merge after U1**
- Nothing deletes more than before, and every Inno path after YES shows a message.
- U1 is the one case where unknown still turns into a silent success, and it's a one-line fix.
- U2 should go in with it.

## Re-review: PR #11 at 2af3352 (2026-12-08)

**Method:** read the diff (tests only). Built the launcher tests from a scratch export: 79/79 pass. Ran the mutations below, all restored.

**W1: closed.**
- All five checks are now `CHECK(!x.has_value() && x.error().find(...) != npos)`. `.error()` is reached only when there is no value, so it
  can't hit undefined behaviour.

| Mutation | Result |
|-|-|
| W1a: q1's refusal says "xyzzy" instead of "backup" | **KILLED** (was: survived) |
| M1: the backup refusal removed | KILLED, with a clean summary ("79 tests, 4 failures", exit 1). It segfaulted before |
| "signed checksum" changed to "signed sum" | KILLED by all three checks that look for it |
| "is missing from the package" changed to "is absent from the package" | **survived** (see W3) |

**W2: closed.**
- The test also checks that no file `C` appears in the target, and that the working folder's listing is unchanged across the job. That
  catches both places a drive-relative write could land on Windows.
- It still passes on Linux, where the names are ordinary.

**W3. Low (new, older than this PR): the "missing" message check matches the file name.**
- The test's extra manifest entry is named `missing.dll`, so any refusal that names the file contains "missing", whatever it says.
- **Fix:** look for `"is missing from the package"`, or rename the entry, for example to `extra.dll`.

### Verdict: PR #11 at 2af3352 - **merge**
- W1 and W2 are closed, a regression can no longer crash the run, and the message checks now run.
- W3 is a one-word follow-up.

## Re-review: PR #13 at 148d4df (2026-12-08)

**Method:** read the diff. Built the launcher tests from a scratch export: 83/83 pass, with the new permission test actually running (not
root here). Ran the two mutations below, both restored.

**U1: closed.**
- A path now counts as gone only when `symlink_status` says "not found" with no error. Any other error, such as no permission, counts it
  as left.
- `uninstall_counts_files_it_cant_look_at_as_left` reproduces my probe: exit 13, at least 2 left, the files and `install.toml` kept.
- It first *proves* the folder is unreadable, and skips (with a line saying so) as root or on Windows, where the permission bits don't
  block. So it can't pass vacuously.
- **Mutation:** with the old `fs::exists(status)` restored, the test is KILLED.
- **Info:** on Windows it always skips, so a folder whose ACL refuses access is covered by the code (the same error path), but not by a
  test there.

**U2: closed.**
- The journal and marker are removed last, and only when `left == 0`. So a partial delete leaves the folder recognisably ours, and
  `uninstall_can_be_retried_after_a_partial_delete` shows the retry ends with code 0 and removes the marker, journal and record.
- **Mutation:** with them always removed, the test is KILLED.
- **Side effect:** if the leftover isn't really ours (something else standing at a game file's path), every retry ends with 13 again,
  which is the honest answer.

**U3: closed.**
- Code 11 now says the files "are yours to keep", and the "you can delete them yourself" advice is left out for it.

**No path deletes more than before:**
- The same paths are removed.
- The journal and marker are now kept in more cases, not fewer.

### Verdict: PR #13 at 148d4df - **merge**

# Review: PR #30 feature/release-pubkey at 2d8d8cd (2026-12-09)

**Scope:** one commit on main.
- `release/minisign.pub`.
- The signing step's message in `release.ps1`.
- `RELEASING.md` step 2.
- Launcher test `release_key_compiled_in_is_release_minisign_pub`, plus `EATLEAD_RELEASE_KEY_FILE` for the standalone test target.
- The no-password choice is Dan's and was not re-examined.

**The key file.**
- It decodes to 42 bytes: `Ed` (the legacy Ed25519 algorithm the updater reads), then key ID `7AD2E2C355502E59` (bytes 2–9, shown little-endian as minisign shows it), then the 32-byte public key.
- It matches the commit message and RELEASING.md.
- `release.ps1` still refuses a non-Ed25519 or missing `minisign.pub` (lines 86–94), and checks its own signatures against it with `eatlead-disc-tool verify-sig` (lines 180, 340).

**The embedded key is the only one the updater verifies against.**
- `ReleaseKey()` parses the bytes embedded from `release/minisign.pub`.
  - `embed_bytes.cmake` runs before the standalone/SDK split, so the shipped Windows launcher embeds the same file.
  - A missing or unparsable file gives the all-zero key, and `CheckForUpdate` then refuses with "this build has no release key". So the fallback can't accept anything.
- `MakeContext` sets `context.key = ReleaseKey()`. It is the only `UpdaterContext` built (update_flow.cpp:117, 236, 260).
- `MinisignVerify` is called in exactly two places:
  - `CheckForUpdate`, with `context.key`, before the manifest is parsed.
  - The `eatlead-disc-tool verify-sig` CLI, which takes a key file argument and has nothing to do with the update path.
- No setting, environment variable, debug or dev key, or skip-verification switch exists. Searched launcher/ and src/ for `insecure|skip_sig|no_verify|unsigned|dev_key|test_key|EATLEAD_*KEY`; the only hits are the CMake lines above.
- A custom `feed_url` still needs a signature from this key.
- The cached check (`check.toml`) only shows a version and notes. Accepting it runs `CheckFeeds` again (fetch and verify) before any download. A tampered cache can show a fake offer but can't install anything.

**Test, and mutations.**
- Built in scratch from `git archive` of 2d8d8cd: standalone launcher, clang-20, Release, -j4. Result: 139 tests, 0 failures, the new test ok.

| mutation | result |
|---|---|
| a valid key with a different key ID embedded | FAIL (line 151) |
| the same key ID with a different key embedded | FAIL (line 151) |
| `ReleaseKey()` returns the all-zero fallback | FAIL (lines 151, 152) |
| `release/minisign.pub` absent (embeds `0x00`) | FAIL (lines 147, 149) |
| restored | 139 / 0 failures |

- The worktree was never touched.

**RELEASING.md: accurate.**
- It says the key has no password, by Dan's choice, and gives the cost in bold: anyone who can use Dan's Windows account can sign an update every install accepts.
- It says the backup is Dan's job, and that the backup can sign too.
- Loss and leak: builds trust only their compiled-in key.
- `-W` is minisign's "don't encrypt the secret key" flag. `.gitignore` has `*.key` and `release/out/`.

Nits, none blocking:
- **RK1: name SSH in the trade-off.** "Anyone who can use Dan's Windows account" includes every SSH login to that account on the build PC, and the agents on this server use that login. Say so in one clause, so the reader knows the signing surface is wider than the keyboard. Also add, under "if it leaks", that copies already installed keep trusting the leaked key until each player reinstalls by hand: there is no revocation.
- **RK2: `notes/installer.md:495–496` is now wrong.** It still says the key is password-protected and that the script asks for the password, so a release can't be cut unattended. Update it, or point it at RELEASING.md.
- **RK3: the keygen command writes the public key to `%USERPROFILE%\.minisign\minisign.pub`,** while the text says it's committed as `release\minisign.pub`. Add the copy step, or `-p release\minisign.pub` as before, so it reads correctly if the key is ever remade.

**Secrets: none.**
- The diff adds only the public key.
- Every path in the history: no `*.key`, `.sec` or secret-key file was ever committed. Only `release/minisign.pub` and the test vectors (`test.pub`, key `95536BC397189985`, whose secret was documented as not kept).
- The content of every commit (`git log --all -p`): no "secret key" header and no secret-key base64 (`RWQAA…`).
- The only "minisign public key" IDs anywhere are 7AD2E2C355502E59 and 95536BC397189985.

**Not checked here:** the Windows signing run (no prompt, `minisign -V`, verification of the tampered copy) described in the commit. I didn't touch Dan's PC.

**Verdict: merge.** RK1–RK3 are doc nits for a follow-up.
