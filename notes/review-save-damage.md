# Review: PR #39, a copy of the last good save when the save looks damaged (feat/save-damage-copy, head 7f2b58b), 2026-12-11

Independent review. Read-only on the branch. All temporary changes were put back and checked with `cmp` and
`git status`. I didn't use Dan's PC, because another worker holds it.

## Verdict: merge

I found no way the kept copy is lost or replaced, and no way the notice stops someone playing on Windows. The PR does
what finding 2 asked for, both halves. Everything below is low severity. Finding 1 is a test-harness bug that makes one
claim in the PR body untrue. It is a three-line fix, and worth folding in before merge if the author is still on it, but
it doesn't block. The other findings can follow.

## What I ran
- **Builds.** Fresh launcher-test build (`cmake -S port/launcher`, Ninja, clang-20): 216 tests, 0 failures, the same as
  the PR. Fresh game build (preset linux-amd64, Release, `-DEATLEAD_REXGLUE_PREFIX=.../sdk-shared-2/install`, -j4): 0
  warnings of ours. The only one is the existing miniz `#pragma message`.
- `port/tests/run_unit_tests.sh`: all passed.
- `slots_suite.sh` (K N B D L X), with `EATLEAD_RESUME_SEED` set to a `flow_suite.sh G` user folder (level 1 map
  `342be9db1b25fc10`): **53/53**. Run X passed 20/20.
- **The notice's real loop.** Run X never enters it: `--save_slots.debug_notice` answers before the loop starts, and X3
  has no notice. So I drove the real loop under my own Xvfb with xdotool and the damaged-seed setup from run X:
  - With `--gpu.driver=null`: Enter pressed straight away, inside the 0.6 s arm delay, was ignored. A real window close
    (a `WM_DELETE_WINDOW` client message, the same thing a title-bar X sends) logged "closed without dismissing" and the
    program exited. No `notice-seen.txt` was written and no map loaded. The next start showed the notice again and
    logged "already kept"; there was still one copy.
  - With `--gpu.driver=vulkan` (lavapipe), so ImGui really draws: the screen renders cleanly (title, the copy's path,
    the restore line, OK / Open folder, and the pad and keyboard hints). Enter after the arm delay dismissed it, and so
    did a mouse click on OK. Each time `notice-seen.txt` was written with the copy's name.
  - Under null the dialog doesn't take input, so the Enter in that run proved nothing. Only the Vulkan runs count for
    input.
- **Probes** (temporary tests, removed afterwards): see finding 3.
- **Mutations the author didn't list** (launcher unit tests):

  | Mutation | Result |
  |-|-|
  | The `.partial` clean-up removes every entry in before-damage | caught (3 checks) |
  | "Already kept" compares only with the newest copy | **survives** |
  | A backup with no save in it counts as good | **survives** |

  Both survivors are cheap to cover, and neither does much harm. The first makes an extra copy (and a second notice)
  when a save that is already kept goes bad again after the player put it back. The second keeps a profile-only folder
  and points the notice at it. Neither can happen today without the other code changing, so they are test gaps, not
  bugs.
- The branch merges cleanly onto main 52b3ff1. It is 5 commits behind.

## Findings

### 1. Low: the Xvfb retry in slots_suite.sh accepts another server's display
The PR says the suite "retries if the display number is taken". It doesn't. When the number is taken, our Xvfb exits
within milliseconds. The loop's `kill -0` runs first and passes, then `xdpyinfo` gets an answer from the *other* server,
and `break 2` keeps that display. I forced the number onto one I was already running (640x480): **5 of 5 runs** accepted
it with our Xvfb already dead (`xvfbrace.sh` below). The games then run on another worker's display, and `trap` kills
nothing. If that worker's Xvfb goes away mid-run, the failures look like the game's fault.
**Fix:** let Xvfb choose a free display: `Xvfb -displayfd 5 ... 5>"$f"`, then wait until `$f` isn't empty. I checked that
this works on this box. Smaller alternative: after `xdpyinfo` answers, wait briefly and check `kill -0 $xvfb` again.

### 2. Low (Linux only): Open folder freezes the notice when xdg-open doesn't return
`OpenFolder` waits for `xdg-open` (`waitpid`) inside the notice's frame loop. On this server, which has no desktop file
manager, `xdg-open` never returned. The notice stopped drawing and taking input, a click on OK 4 s later did nothing,
and only SIGINT got the program out. That exit was clean: it logged "closed without dismissing". On a normal Linux
desktop `xdg-open` hands off and returns, and Windows uses `ShellExecuteW`, which doesn't wait. Linux is a developer
build only, so players aren't affected. `OpenUrl` has the same pattern but isn't used inside a modal screen. **Fix
(optional):** don't wait for the child. Reap it later, or double-fork.

### 3. Low: the notice remembers only one dismissed copy, and "newest" means the latest name
`notice-seen.txt` holds one name, and `DamageNoticeDue` compares it with the copy whose name sorts last. I confirmed each
case below with a temporary unit test:
- **A healthy save is reported as damaged.** Two damage events leave copies A and B, and the player has dismissed B's
  notice. If they then delete B (the body text says the copy "stays there until you remove it", which invites a tidy-up),
  the next start shows "Your save looks damaged" for A, even though the save is fine. It takes one press, and the press
  is remembered.
- **A folder the player makes in before-damage** (say `my old saves`) sorts after the date names, so the notice shows for
  it with no damage at all. After that, it hides the notice for any real copy that sorts before it.
- **The PC clock goes backwards** (or an earlier copy was made while the clock was ahead): the new copy is kept but sorts
  before the dismissed one, so the player isn't told. The copy is still safe.

None of these loses data. **Fix (later):** append every dismissed name to `notice-seen.txt`, and show the notice for any
kept copy that isn't listed there. That covers all three cases. A smaller fix is to count only folders whose names parse
as a timestamp.

### 4. Info: answers to the review brief
- **Can the kept copy be lost or overwritten?** No, in code. The rotation only touches `1`, `2`, `3` and `new`. The
  `.partial` clean-up only matches `*.partial`, and the mutation where it matched more was caught. A new copy goes in
  under a fresh name, with `-2`, `-3`... when the second is already used, so it never replaces one (the unit test makes
  two copies within one second). The only ways a copy goes are a player action: deleting the slot or clearing Save 1
  (`SlotDataToDelete` includes `save-backups`), which sends it to the Recycle Bin, and PLAYTEST.md says so. Or the player
  deletes it by hand.
- **Can the notice block play, loop, or show at every start?** On Windows it can't block or loop. It takes one press
  (A, Enter or a click) and then the game starts. Closing the window exits cleanly and the notice comes back next time,
  which is the intended behaviour, and I saw it in the real loop. It shows at every start only if `notice-seen.txt` can't
  be written (a read-only or locked folder). That case is logged, and it still only costs one press. The one real freeze
  is finding 2, on Linux only.
- **A false "damaged".** The rotation was already stalled in that case (that isn't new). This PR adds one copy and one
  notice, and nothing after that: the backups don't change while the save counts as damaged, so the "already kept" check
  always matches. Run X3 and the unit test's loop of three starts show this.
- **Disk growth.** One copy, about 320 KB, per *distinct* damage event, and each event needs a good rotation before it.
  The cost per start is reading the backups and every kept copy, which is small.
- **Backups 1-3 all bad.** Nothing is kept and there's no notice; the only trace is a log line. That's a deliberate
  choice (there's nothing to offer), and the PR says so. A one-line "your save looks damaged, no good copy to keep"
  notice is possible, but that's for Dan to decide.
- **The picker, or one slot.** The notice comes after the slot is settled, so it reaches one-slot players (run X1) and
  the copy that a picker restart starts into. The 0.6 s arm delay stops a held A or Enter from the picker dismissing it
  unseen, and the real loop ignored an early Enter.
- **Restore wording.** The kept copy is laid out relative to the slot root (`B13EBABEBABEBABE/445007EB/...`), so "copy
  everything in that folder into `user\`" puts the files in the right places.

## Needs a Windows check (Dan's PC)
1. The notice draws, and responds to the pad (A, X), the keyboard and the mouse.
2. **Open folder** opens Explorer on the copy. If the game was fullscreen, check whether Explorer opens *behind* the
   game window, where a fullscreen player can't see it.
3. Closing the window with the title-bar X during the notice exits, and the notice comes back next start.

## Scripts (in the reviewer's scratchpad, deleted with it)
`xvfbrace.sh` (finding 1), `realnotice.sh` / `realv.sh` / `realk.sh` / `realo.sh` (the real loop under null and Vulkan,
Enter, click OK, Open folder then OK), and `wmclose.c` (sends `WM_DELETE_WINDOW`).

# Re-review: PR #39 at 2bad639 (fixes for findings 1-3), 2026-12-11

## Verdict: merge

All three fixes do what they say. I found nothing new. The two mutations that survived last time are now caught.

## What I ran
- **Builds.** A fresh launcher-test build: **218 tests, 0 failures** (216 plus the 2 new ones). A fresh Linux Release
  game build: no new warnings. The only ones are the existing miniz `#pragma message`, and in the test build an
  existing unused-result warning in `test_uninstall.cpp`, a file this PR doesn't touch.
- `slots_suite.sh` (K N B D L X) with the same `flow_suite.sh G` seed: **53/53**.

## Finding 3 (the notice rule): fixed
`DamageNoticeDue` now returns a copy when two things are true: its folder is named like one of the launcher's copies
(`yyyymmdd-hhmmss[-n]`, checked by `IsKeptCopyName`), and its name isn't in `notice-seen.txt`. `DismissDamageNotice`
appends every launcher-named copy to that file and never lists one twice.
- **Can it hide a real new copy?** No, in practice. A new copy is hidden only if its exact name is already listed. The
  collision check prevents that for copies that still exist. The one way left is that the player deletes a seen copy,
  then the clock goes back to that same second and a new copy is made in it. I'm not counting that.
- **Dismissing marks every listed copy as seen, not only the one on screen.** For older copies not yet in the list,
  that is because the player closed the window during an earlier notice. A start makes at most one copy, so the player
  has already been shown the notice for each of them. That's fine.
- **Can it show for a healthy save?** Only for a launcher-named copy that has never been dismissed. Copying a kept folder
  with Explorer gives "... - Copy", and `IsKeptCopyName` rejects that. If `notice-seen.txt` grows past 1 MB, which
  would take tens of thousands of copies, the file won't read and every copy shows once more. The next dismissal
  rewrites the list. Harmless.
- **Old dismissal files** hold one name and a newline, and the new reader handles them. CRLF lines (a file edited in
  Notepad) are trimmed when read. At worst, `find(name + "\n")` adds a duplicate line, which is harmless.
- **Mutations** (launcher unit tests). All are caught:

  | Mutation | Failures |
  |-|-|
  | The notice ignores the name rule | 5 |
  | Dismissal lists only the newest copy (the old rule) | 7 |
  | Only the newest copy can be due (the clock-back case hidden) | 1 |
  | Dismissal throws away earlier names | 1 |
  | The name rule accepts any name of 15 or more characters | 3 |
  | *Last round's survivor:* "already kept" compares only with the newest copy | 3 (new test) |
  | *Last round's survivor:* a backup with no save counts as good | 4 (new test) |

  The source was restored and checked with `cmp`, and the suite passed 218/0 afterwards.

## Finding 2 (xdg-open): fixed
`sh -c 'xdg-open "$1" </dev/null >/dev/null 2>&1 &' sh <path>`: the path only ever reaches the shell as `$1`, inside
double quotes, so it is never parsed as part of the command. `sh` exits at once, and the launcher reaps it with
`waitpid`. The `xdg-open` it started belongs to init, which reaps it later. I tested it with a harness that linked the
real `open_url.cpp` and put a fake `xdg-open` first on PATH. The fake logs its `$1` and then sleeps 30 s, standing in
for one that never returns.
- **No waiting:** 54 calls took 0.04 s in total.
- **No injection:** the folder names `$(touch PWNED1)`, `` `touch PWNED2` ``, `x;touch PWNED3`, `q"uote`, `a'b`,
  `back\slash`, `with space` and `-n` all reached `xdg-open` byte for byte. No file was created.
- **No zombies:** the test process had 0 zombie children afterwards. A file instead of a folder is still refused.
- **Side effect:** on Linux, `OpenFolder` now returns true whenever `sh` started, so "The folder couldn't be opened"
  never shows there, even with `xdg-open` missing. The header says so ("true means it was asked to"). Linux is a
  developer build only, and Windows still reports `ShellExecuteW` failures. Fine.

## Finding 1 (Xvfb): fixed
`Xvfb -displayfd 5` picks a free display itself and only writes the number once the server accepts connections. The
suite waits for the number (up to 10 s), gives up if Xvfb died, and the trap kills it. I started three `-displayfd`
servers at the same moment: they got :1, :0 and :2, all stayed alive, and all answered `xdpyinfo`. The suite's own run
used this path.

## Still needs a Windows check (Dan's PC)
This hasn't changed since the first review: the notice's drawing and its pad, keyboard and mouse input. Also check
**Open folder** in Explorer, including whether Explorer opens behind a fullscreen game window, and that the title-bar X
during the notice exits the program.
