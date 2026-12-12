Reviewed PR #47 at 558c3d8 (after the merge of main) with SDK af22f27.

# Review of PR #47 (Display type), head 558c3d8, SDK af22f27

## Verdict: merge
I found no bugs. Brightness and Display type don't fight, either in the code or in real game runs. There are three small documentation and wording nits, and none of them block the merge.

**Fast-forward the fork's `eatlead/main` to af22f27 before or together with the merge, and keep `eatlead/main-next` until then.** Right now `main-next` is the only `eatlead/main*` branch holding the pinned commit.

## 1. SDK merge: clean
- **Contents:** af22f27's parents are 306e250 and 09929b5a. The merge has no hand edits, and its diff against 306e250 is the same as the display-gamma-type branch's own diff (4 files).
- **Also new to the port:** its old pin was f0c1a4a, so it picks up 306e250 too. That commit only adds a comment.
- **Patch count:** 15 is right: 11 commits and 4 merges. The built SDK reports 0.13.1.15.
- **Version check:** it accepts 0.13.1.15 and anything higher on 0.13.1. It refuses 0.13.2 and 0.14.0, which is the existing design, so moving to a new base still means editing that file.

## 2. Port conflicts: all correct
- **Conflict hunks:** the Display rows, `main.cpp`, and both places in the unit test keep both sides in full.
- **Other hand edits:** the merge's only other change is the two Up counts in `settings_menu_suite.sh`.
- **Current main:** the branch already contains today's `origin/main`, so merging adds nothing further.

## 3. Gamma ownership: the author's claim holds
- **One writer:** the game stores its gamma value in only one place, the setter that #43 hooks. The only other writer is #43's own Brightness code. Display type never writes it.
- **No lost changes:** the game clears the "rebuild" flag first and then reads the gamma. Both features raise the flag from the same world tick on the game thread.

I ran it on D3D12 and measured the average brightness (0–255) of the presented title screen:

| State | Brightness |
|---|---|
| TV, 40% (default) | 50.7 |
| PC monitor, 40% | 62.6 |
| TV, 70% | 57.8 |
| PC monitor, 70% | 70.4 |
| Both changed in the same tick (to TV, 70%) | 58.2 |
| Restarted with PC monitor and 70% saved | 70.7 |
| After Reset page | 50.4 |
| Restarted after Reset page | 50.7 |

- **Carry-over from the save:** I saved gamma 0.60 in the game's own Options, then started with no port settings and picked PC monitor. The carry-over applied 0.60 and left the display type alone.
- **Game's own setter:** when the profile loaded, the game tried to set 0.60 and got our value instead.
- **After a reset:** the old profile value did not come back on the next start.
- **Pause menu in level 1:** Options opened PC Settings. Both rows applied within about 35 ms while paused, and were saved.

## 4. Row counts: right
- **G and H1:** four Ups is correct on Linux. Windows needs five because of the disc icon row, as the notes say.
- **Run W:** its two Ups stop at the cursor row, below the new one, so it is unaffected.
- **Other suites:** no other suite or autoplay script counts past the new row.

## 5. Other clashes: none
- **#48, Reset:** I started the game as Recomp Launcher does and used Reset all. Display type and Brightness were reset. The updater's channel, check interval and check-on-start settings were left alone.
- **#48, data folder:** Display type saves through the same config file as every other setting, and that file follows the launcher's data folder. I confirmed the default location by reading the code only, because the rules make me pass my own paths.
- **#46:** no overlap in code or rows.

## Nits (not blocking)
1. `README.md:146` still says the pinned SDK reports 0.13.1.11. It should say 0.13.1.15.
2. The comment at `port/cmake/EatleadSdkVersion.cmake:10` and `notes/brightness.md:276` name `eatlead/main-next`, which will be out of date after the fast-forward.
3. The help text says "Changes straight away", but a change made while the attract movie plays waits until the movie ends. Brightness does the same. I confirmed both then apply correctly.

## Tests
- **Build:** `build-main.ps1` with the SDK step succeeded, and the pin stayed at af22f27.
- **SDK tests:** the video tests passed (44 checks). The full kernel set had 939 passed, 11 skipped and none failed.
- **Port unit tests:** all 13 C++ tests and the SDK version check passed. `toml_config_test.sh` couldn't build here because it uses `-fPIC`, which clang on Windows rejects, so it needs your Linux run.
- **Game runs:** the final run of each scenario finished with no script failures. Earlier attempts failed on mistakes in my own scripts, and I ended one of those games myself when it hit my time limit.
- **Not run:** the Linux headless suites, as agreed. I only checked G and H1's counts by reading them.

## Cleanup
- My worktree, run folder, captures, scheduled task and slot locks are gone. I made no commits or pushes, and no files in Dan's own game folders changed.
- I left one thing that isn't mine: a CMake registry entry pointing at `wt-rv-displaytype`, whose folder is now empty.

