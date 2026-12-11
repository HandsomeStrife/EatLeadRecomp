# Review: PR #37, save slots (feat/save-slots, head a450e4e), 2026-12-11

Independent review, focused on data loss. Read-only on the branch. Dan's PC was off and wasn't used.

## Verdict: not yet. Two small fixes first, then merge

I found no path that deletes, overwrites or hides an existing save. Dan's save becomes slot 1 in place:
`SlotLayout::Root(1)` is `paths.UserRoot()`, the exact value `Configure` set before. Nothing is moved, and run K shows
backup 1 is byte-for-byte the seed. Delete only ever moves files. Folder names are numbers, so a slot name never reaches
the filesystem. The lock can't go stale after a crash.

What isn't right yet is the new safety net, the backups. It promises more than it does (findings 1 and 2), and a crash
during a rotation drops a generation (finding 3). None of these is a regression, since main has no backups at all. But
PLAYTEST.md tells players "a save that looks damaged ... is not copied, so the older good copies stay", and that is only
true for a save cut short. Fix 1 and 3 (a few lines each in `save_slots.cpp`, with tests) and correct the wording, then
merge. Finding 2 is a design decision for Dan and can follow.

## What I ran
- Fresh builds: the launcher tests (`cmake -S port/launcher`, clang-20) and the game (preset linux-amd64, Release,
  `-DEATLEAD_REXGLUE_PREFIX=.../sdk-shared-2/install`, -j4).
- Launcher `ctest`: 211 tests, 0 failures. `port/tests/run_unit_tests.sh`: all pass.
- `port/tests/headless/slots_suite.sh` (seed: a `flow_suite G` user folder): **34/34 pass**, 0 failures.
- Probes: a small program linked against `libeatlead_launcher_core.a`, calling `RotateSaveBackups`, `SlotLock`,
  `ChooseStartSlot`, `CleanSlotName`, `DeleteSlot` and `MoveToTrash` on scratch folders. Results are quoted below.
- Mutation tests the author didn't list, each applied, built, run, then restored (`git status` clean afterwards). **All
  caught:**

| # | Mutation | Failures |
|-|-|-|
| M1 | backups: drop the "backup 1 already equals the save" check (every start rotates) | 7 |
| M2 | picker not shown when the slot is in use by another copy | 1 |
| M3 | Play without re-checking the lock | 2 |
| M4 | the delete question ignores No | 5 |
| M5 | rotation removes every backup instead of the fourth | 18 |
| M6 | DeleteSlot accepts a slot that isn't a folder of its own | 1 |
| M7 | `EATLEAD_SAVE_SLOT` ignored | 1 |
| M8 | `slots.toml`'s last slot used without checking it exists | 1 |

## Findings

### 1. Medium: a right-size save that isn't a game save counts as good, and a damaged profile isn't checked at all
`RotateSaveBackups` (`save_slots.cpp:476-485`) only checks that each `Save*.sav` is 316388 bytes. A file of the right
size with garbage or zeros in it is backed up as good. That is a known NTFS failure after a power cut: the new size is
committed but the data isn't. `Profile1` isn't checked at all. Probe:
- good save, then three different right-size garbage saves, one per start: **Rotated** every time. Backups 1-3 are all
  garbage and the good save is gone.
- good save, then `Profile1` cut to 0 bytes: **Rotated**.

Each bad state can only push out one generation (a repeat start gives `kSame`). But together with finding 2, a bad save
still reaches the last good backup in three sessions.
**Fix:** treat a save as good only when its map id at offset 8 is one `ChapterOfMap` knows (`ReadProgress` already reads
it), and `Profile1` as good only when it is non-empty (or 4100 bytes, if that size is fixed like the save's). Otherwise
return `kDamaged`. Add a test for each, and mutation-test them.

### 2. Medium (design): nothing keeps the last good backup once the save is damaged, and nobody is told
When `kDamaged` fires, the only trace is a log line. A one-slot player never sees the picker, so never sees its "may be
damaged" label. What happens next: the game fails to load the cut-short save, the player starts again, and that new run
writes valid saves. Each of the next three starts after a checkpoint rotates once, and the last copy of the old run is
gone. The same three-session window applies to the retail Select Map overwrite, the case that started this work.
**Options:** (a) on `kDamaged`, copy backup 1 once to `save-backups\before-damage\` and leave it out of the rotation;
(b) show a one-line notice in the launcher ("your save looks damaged; a copy is in ..."); (c) both. (a) is about 15
lines. This is Dan's call. The PLAYTEST.md wording should match whichever he picks.

### 3. Low: a crash during a rotation loses one more generation on the next start
The rotation is: remove 3, rename 2→3, rename 1→2, rename new→1. If the program is killed after 1→2 and before new→1,
the next start finds no `1`. It then removes `3` (old backup 2) and moves `2` to `3`. Probe: backups A3/A2/A1, killed
there, next start with A4 gives `1`=A4, `2`=missing, `3`=A3. A2 is lost for no reason. The window is milliseconds, but
crashes are the reason these backups exist. **Fix:** shift only into a gap. If `1` is missing, don't drop `3`; more
generally, move i→i+1 only while i+1 is taken. Add a test that starts from a gap.

### 4. Low: rolling back from a slot n > 1 silently plays slot 1
A rollback (PC Settings or the start-up offer) restarts into the previous version. That version knows nothing about
slots, so it ignores `EATLEAD_SAVE_SLOT` and `user-slots\`, and it plays `user\`. A player who rolls back while on Save 2
is now playing, and writing, Save 1. They will probably notice on Continue. A Select Map overwrite there would hit Save 1.
**Fix:** one sentence in the rollback question when the slot isn't 1, or a line in PLAYTEST.md.

### 5. Low: the "in use" message can't be acted on when the other copy is invisible
The lock is an OS lock (`flock`, `LockFileEx`), so a crash or kill releases it. A read-only lock folder counts as free
(probe: `TryLock` true, `Held` false, `SlotInUse` false). So nothing stale locks a player out. The one remaining case is
an old copy hung in its teardown with no window. It keeps the slot "in use", and the message says "Close it first",
which a player can't do with nothing to see. **Fix:** add "(or end eatlead.exe in Task Manager)", or show the holder's
process. Related: when the picker retakes the same slot and the 1 s retry fails (`launcher.cpp`, "taken by another copy
meanwhile"), the program closes with only a log line. That needs a message, but nothing is lost.

### 6. Info: checked and fine
- **Upgrade from playtest.2:** slot 1 is `config_root/user`, identical to the old `UserRoot()`. Portable slot 1 leaves
  the SDK default (`{app.root}/user`), and `SettleSaveSlot` refuses to lock or back up any folder the game won't use.
  `save-backups` is inside `user\`, but resume's `SaveOnDisk` and `GameSaveFolders` only look at
  `<root>/<profile>/445007EB`, so they never read a backup as a save. The SDK loads achievements at title load (after
  the picker), so deleting the slot you're on and then playing it doesn't write old unlocks back.
- **Restart into a slot:** `slots.toml` gets `last` before the restart. A kill or a failed `CreateProcessW` therefore
  lands the next desktop start on the new slot, with the picker (now more than one slot). The SDK's own restart (PC
  Settings) relaunches after full teardown, so the slot lock is already free. The launcher's restarts pass
  `lpEnvironment = nullptr`, so `EATLEAD_SAVE_SLOT` is inherited. The env value is parsed strictly ("02", " 2", "1/../2",
  -1 and a deleted slot all fall back to `last`, then to 1, with `from_restart` false).
- **Uninstall:** No keeps all of `{userappdata}\EatLeadRecomp`. Yes removes it all, with the question now naming every
  slot. `--delete-game-files` leaves the slots (unit test).
- **Names:** `CleanSlotName` strips control characters and broken UTF-8. Path characters (`../`, `\`, `:`, `CON`) stay,
  harmlessly: names only go into `slots.toml` through toml++'s writer. Folders, lock files and the `deleted-slots`
  target are numbers and timestamps only.
- **Delete paths:** slot n moves its whole folder; slot 1 moves only `<profile>\445007EB`, `achievements` and
  `save-backups`, and keeps `user\`, `cache` and other profile folders (probe). A link or junction in place of a slot is
  refused. A second delete of a recreated slot in the same second fails safely on Linux ("Directory not empty").
- **Accidental delete:** pad: X opens the question with No lit, a held direction can't carry in, A answers the lit
  choice, B and BACK answer No. Keyboard: queued keys and a latched Enter are dropped on the screen change, Esc is No,
  and Delete is ignored inside the question. Mouse: the click that opened the question is suppressed. No ImGui keyboard
  or gamepad navigation is enabled, so Space can't press a focused Yes.

## Needs a Windows check (Dan's PC)
1. **Recycle Bin:** deleting Save 2 and clearing Save 1 both land in the Bin and restore from there. Then, on a folder
   Windows can't recycle (a drive with the Bin off, or a redirected/network `%APPDATA%`): does `FOF_WANTNUKEWARNING`
   ask before deleting for good despite `FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI`? Does that question show in
   front of a fullscreen window (`hwnd` is null and the UI thread waits in `join()`)? If it doesn't, the string "They go
   to the Recycle Bin" isn't true there.
2. **Restart:** Switch save → Restart now → picker; pick a new slot → the program restarts into it (`EATLEAD_SAVE_SLOT`
   across `CreateProcessW`); an update and a rollback while on Save 2 (finding 4).
3. **File locking:** two copies on one slot (the second gets "in use"); kill the first in Task Manager → the second's
   picker frees the slot within 2 s; a read-only `slot-locks` doesn't lock anyone out.
4. **Pad, keyboard, mouse at the idle frame rate:** quick taps, a held stick into the delete question, Delete then Enter
   (must answer No), and double-clicking Delete (the second click must not land on "Yes, delete").
5. **Dan's real upgrade:** install the build over playtest.2 and confirm Save 1 shows his chapter and Continue loads it,
   and that `user\save-backups\1` appears.

## Not covered
The chapter table order beyond level 1 (the author flags it as inferred). Drawing and input of the picker on Linux:
headless can't drive it, and its logic is unit-tested.

# Re-review after the fixes (f7318a5), 2026-12-11

## Verdict: merge
Findings 1, 3, 4 and 5 are fixed, each with tests that fail when the fix is undone. Every real save on this machine
passes the new rule, and garbage doesn't. No new data-loss path. Finding 2 (keeping a copy from before the damage, and
telling the player) waits on Dan; PLAYTEST.md now states the three-change limit plainly. One check remains for Dan's PC
before release (R1).

## What I ran
- Fresh launcher test build: **214 tests, 0 failures**. `run_unit_tests.sh`: all pass. Fresh Release game build;
  `slots_suite.sh`: **34/34**. Run K's log reads "save backed up", then "backup 1 is already this save".
- **The rule against real saves.** I searched the whole server for every `Save*.sav` and `Profile1`: 132 saves (69
  distinct) and 134 profiles, the same 132 the author counted. Run through the compiled `LooksLikeGameSave`: **132
  accepted, 0 rejected**. Every profile is 4100 bytes. Every save starts `00 01 BD 17`. Map ids: 81 are level 1
  (`342BE9DB...`) and 51 are 0. The disc has exactly ten maps (`Maps\*.map`): the eight levels, the intro and the front
  end. So "a known level or 0" accepts every map a checkpoint can name. The level *order* doesn't matter to this rule,
  only to the chapter shown in the picker.
- **The rule against garbage** (probe with a real save of each kind as the base): all zeros, all 0xBE, a broken header,
  one bit flipped in the map id, the front-end map id, a 0-byte or 4099-byte profile → **Damaged** (not backed up). A
  real new-game save and a real level 1 save → **Rotated**.
- **Rotation into a gap**, every combination of backups 1-3 present before a start (the new save tagged 99, the old ones
  10/20/30):

| Before | After (1, 2, 3) |
|-|-|
| none | 99, -, - |
| 1 | 99, 10, - |
| 2 | 99, 20, - |
| 1 2 | 99, 10, 20 |
| 3 | 99, -, 30 |
| 1 3 | 99, 10, 30 |
| 2 3 | 99, 20, 30 |
| 1 2 3 | 99, 10, 20 (30 dropped, the only case that drops one) |

  No backup 4 in any case. The gap from finding 3 (killed between renames) now loses nothing.
- **Mutations of the new guards: all caught.**

| # | Mutation | Caught by |
|-|-|-|
| N1 | header not checked | 6 failures |
| N2 | map-0 saves rejected (the guard worse than the hole) | 2 |
| N3 | any map id accepted | 5 |
| N4 | profile size not checked | 8 |
| N5 | the old rotation (gap ignored) | 3 tests |
| N6 | nothing dropped when 1-3 are all full | 1 |
| N7 | `Taken()` keeps the choice | 3 |
| N8 | `Taken()` doesn't say "in use" | 1 |

## Checks of the other fixes
- **Rollback wording (finding 4):** `slots.rollback_note` exists in all five languages. Each says the older version
  has no slots, will play the first slot rather than this one, and keeps the others. The terms match the picker's own
  strings (emplacement, Speicherplatz, slot di salvataggio, ranura). It shows only when the slot is above 1, both in the
  in-game rollback question (in the player's language) and in the start-up rollback offer (English, like the rest of
  that dialog). Dev mode (`--app.user_root`) reports slot 0, so no note.
- **"Taken meanwhile" (finding 5):** the picker now comes back instead of the program closing. The loop only goes round
  again after the player chooses again, so it can't spin. A scripted `debug_pick` run stops on the second pass instead
  of looping. Picking the same slot retries the lock; picking another slot goes down the restart path with that slot.
  `slot` is only used after a successful `TryLock`, so it can't play a slot it didn't lock. `Taken()` only says "in use"
  if the slot still is. A brief hold by another copy's picker just frees it. Not driven at game level: the window is a
  race between `Play()`'s check and the lock, which headless can't produce. The logic is unit-tested (N7, N8).
- **"In use" message:** now names Task Manager in all five languages.

## Remaining (not blocking)
- **R1, check on Windows before release:** the header `00 01 BD 17` has only been seen in new-game and level 1 saves.
  It isn't a length field (save data runs to offset 294743), so it's most likely a format version, constant for every
  level. If a later level's saves differed, the result would be no *new* backups while in that level. Existing backups
  are kept, nothing is lost, and the only sign is the log line "NOT backed up, it looks damaged". Check: Dan's real save
  (from wherever he got to) and one save from level 2 or later should log "save backed up". Optional hardening if
  wanted: require the header only when the map id is 0, where it's the only thing telling a real save from zeros.
- **R2, info:** a right-size file whose header block was written but whose map id and the rest are zeros passes as a
  map-0 save. A power cut that kept only the first block could do that. It costs at most one generation, and a repeat
  start gives "Same". Acceptable.
- **R3, nit:** the rollback note says "the first save slot". The picker calls it "Save 1", or the player's own name for
  it. Naming it would be clearer.
- **Finding 2** is still open, pending Dan.

The Windows list above still applies, plus R1.
