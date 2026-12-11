# Review: fix/slot-picker-polish (PR #42) at cc40ac6 (2026-12-11)

**Scope:** the save-picker fixes from notes/wincheck-2026-12-11.md: Windows' "delete permanently?" answered No
(`ShellDeleteResult`, the picker's cancelled branch and its partial check), the slot list's font scale, the cursor after a
delete, the key hints, the map-id-0 "Started" label, and the Rollback row hidden when no previous version is kept.

**Method:**
- Read the diff and the code around it: `DeleteSlot`, `SlotDataToDelete`, `MoveToTrash`/`RecycleWindows`, `Refresh` and every
  caller (including the launcher's 2-second refresh), the dialog's Enter/Esc handling, `CanRollback`, `MarkHealthy`, the
  startup rollback, and the Rollback row's action.
- Built cc40ac6 fresh (`linux-amd64` preset, shared SDK `sdk-shared-2`, -j4): OK, toml check OK.
- Launcher tests (`cmake -S port/launcher`, clang-20): **218/218**. `run_unit_tests.sh`: all passed.
- `slots_suite.sh` on that build, seed = a copy of a level save (map `342be9db1b25fc10`): **34 PASS, 0 failures**, exit 0.
- 3 mutations of my own (below), on top of the author's 11.
- Looked at four real map-id-0 saves from earlier runs: all have the header, map 0, and only 75 non-zero bytes after the
  first 16 (a level save has ~268,000), so "Started, no checkpoint yet" is a fair label. The state is only used for the
  label (`slot_picker_dialog.cpp`), never for a decision.
- Scratch deleted afterwards. Dan's PC not touched.

## Verdict: merge

Nothing here makes the delete path less honest than it was, the cursor change can only make Enter play a slot (never
delete or overwrite), and the Rollback row is hidden only when the same predicate the startup rollback uses
(`CanRollback`, same program folder) says it would fail. Two small follow-ups and a Windows check below; none blocks.

## The questions asked

**Can "cancelled" say "Nothing was deleted" when something was?**
- For slots 2+ there is one path (the slot folder), and the wincheck saw 0x4C7 with everything kept. Fine.
- For slot 1 the paths are read *before* `DeleteSlot` and checked for existence after; any missing one gives
  kDeleteStopped. My mutation A (read them after) is caught by `picker_delete_cancelled_after_part_was_recycled`.
- Two small gaps, both "unknown reads as reassuring":
  1. **A real error with `fAnyOperationsAborted` set is safe now but untested.** `ShellDeleteResult(0x7C, true)` returns the
     error (correct: it doesn't claim nothing was deleted). Mutation G, `(code == 0 && aborted)` → `aborted`, makes it
     "cancelled" and **survives all 218 tests**. Add `CHECK(!cancelled(0x7C, true))` to `slots_windows_delete_result`.
  2. `all_kept` counts a path whose status can't be read (`symlink_status` error → `file_type::none`) as kept. Unlikely in
     the player's own folder, but the harmless answer when unsure is "part may be gone" (kDeleteStopped). Small fix: count a path as kept
     only when it can be seen to exist (`fs::exists(path, ec) && !ec`).
- **kDeleteStopped's wording can be wrong in one case:** if the player answers *Yes* to "delete permanently?" for one of
  slot 1's folders and *No* for a later one, the first is gone for good, not "already in the Recycle Bin". Suggest "Deleting
  stopped. Part of that save was already deleted (it may be in the Recycle Bin); the rest is still here." Low; needs two
  folders Windows can't recycle.

**Can it leave a slot half-deleted without saying so?** Not through anything this PR added. One pre-existing hole the
Windows check should settle: if Windows treats No on one of several items as "skip" and returns 0 with
`fAnyOperationsAborted` false, `DeleteSlot` reports success ("Deleted.", the name erased) while that folder is still there.
That can only happen on slot 1 (several items). If the check shows it, the fix is to confirm after a successful trash that
every path is gone, and fall into the kDeleteStopped branch if not.

**Can the cursor change make Enter destructive?** No. The rule only fires when the selected slot vanished (`selected != 0`
and the clamp left the cursor on "New"), and it moves the cursor to a slot, where Enter is Play. Play doesn't delete or
overwrite anything, and checks the lock first. Delete from there still opens the question on No. Enter is read once per
frame (`EnterThisFrame`), and the Yes that confirmed the delete is consumed by `Answer` in the confirm screen, so it can't
also play. Mutation C (drop `selected != 0`) is caught. The 2-second background refresh can't trigger it: with the cursor on
"New" there is no selected slot.

**Does hiding Rollback ever hide it when a rollback is possible or scheduled?**
- Scheduled: never (the row stays while `updater.rollback_on_next_start` is true, tested).
- Possible: `PreviousVersionKept` is `CanRollback(MakeContext(paths, nullptr))`, read at title launch, after the startup
  update work. The startup rollback calls `CanRollback` on the same `program_dir`, so a hidden row is a rollback that would
  have ended in "No previous version" anyway. A previous version can't appear mid-session (backups are only made while an
  update is installed at startup).
- The other direction is not new: with "Keep previous version" off, the health timer's `MarkHealthy` deletes the backup
  60 s in, and the row (read at launch) stays visible though rollback would now fail. Same as before this PR.
- Not unit-tested: the one-line wrapper and the `main.cpp` call. Inverting `PreviousVersionKept` would hide the row after
  every real update and no test would notice. `CanRollback` itself is covered by the updater tests. Windows check below.

## Mutations
| | Mutation | Result |
|-|-|-|
| A | picker reads the slot's paths after `DeleteSlot`, not before | caught (`picker_delete_cancelled_after_part_was_recycled`) |
| G | `ShellDeleteResult`: any aborted operation is "cancelled", even with an error code | **survived** (218/218) |
| C | cursor rule without `selected != 0` | caught (`picker_delete_keeps_a_slot_selected`) |
Each restored with a copy of the original file; `git status` clean afterwards.

## Needs a Windows check
1. Slot rows at the dialog's font size at 1080p, and the list's height/scroll still fits (bug 4's fix is drawing only).
2. Slot 2 with the 4 TB sparse file: Delete → Yes → Windows' No: "Nothing was deleted." in normal (not warning) colour, name
   kept, every file still there.
3. Slot 1 with only the second of its folders unrecyclable (e.g. the sparse file under `save-backups`): No → expect "Deleting
   stopped...", and the save folder in the Recycle Bin. Then the reverse (first folder unrecyclable): what `SHFileOperation`
   returns and whether the later folders are recycled anyway. This is what settles the "Deleted. but still there" question.
4. Delete the last slot with Enter on Yes: cursor lands on the slot above, nothing starts until Enter is pressed again.
5. Fresh Setup install: PC Settings → Updates has no Rollback row. After a real in-app update: it does.
6. The key-hint lines on "New save slot" and on the delete question, in one long language (German) at 1280x720.
