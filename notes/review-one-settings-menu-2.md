# Re-review of PR #43 (feat/one-settings-menu at 52e3e22)

**Verdict: not yet.** The merge is clean, and the fix works when B is pressed one at a time. But R1 is not fully fixed: I reproduced it on Windows on two ordinary paths, and both times the game wrote Profile1 (op 14).

## What I ran
- **Build:** Windows Release build of 52e3e22 with clang, skipping the SDK step (the SDK pin is the same as main).
- **Unit tests:** all 11 pass with VS clang. That includes `game_options_logic_test` and `settings_menu_logic_test`.
- **Game runs:** six runs, one at a time under `pc.lock`, each with all four of my own roots including `--app.config_file`. Input came from the game's scripted autoplay. I never sent keys or clicks to the desktop myself.

## Findings

### F1. Pressing B twice quickly brings R1 back (bug, fix before merge)
Run b: on the layout screen I pressed B, then B again 0.22 s later. The help text invites this: "Press Back twice".
- 33.146: the layout closes and the guard switches to "only B reaches the game's Options".
- The second B arrives while the game's Options isn't taking input yet, so the game ignores it.
- 33.646: the game always runs `<TempObject1>.Hide(` 0.5 s after the layout closes. That Hide is within 1 s of the second B, so the guard reads it as the Options closing and turns itself off ("back on the menu").
- The game's Options is still open with full input. The test's Lefts and stick moves then led to `DG_YesNo`, and A on YES ran **op 14: Profile1 written**.

The second Hide appears in every main-menu run (b, d, e). The author's notes saw it too, and treated it as harmless because "one press closes one screen". That only holds when no second press is pending. In the pause-menu run (c) there was no proxy and no second Hide.

**Possible fixes:**
- Ignore Hide ops for about 0.6 s after entering the "game's Options" step.
- Or count only a leave press made after the layout's Hide.
- Better: tell the Options close apart directly, without timing.

**Missing test:** a unit test and a suite run with B, about 0.2 s gap, B.

### F2. After 60 s on the layout screen, R1 is back in full (bug)
Run d: the walk reached the layout screen and the script waited there 64 s.
- 21:22:32: "guard off (timed out)".
- Then B, Up ×4, Left ×4, B led to `DG_YesNo`, and A ran **op 14: Profile1 written**.

The notes describe the timeout as costing at most a minute on B alone. In practice it also removes the protection on the screen that follows. Anyone who leaves the pad picture up for a minute is back to R1.

**Possible fix:** on timeout, keep a guard on the game's Options (only B allowed) instead of switching it off. A safer timeout would allow B and BACK only.

### F3. Any other dialog ends the guard (same class as F2, by reading the code, not run)
`OnShow(kOther)` while guarding calls `Stop`. If a storage or disconnect prompt pops up over the layout screen or the game's Options, then once it's dismissed the player is back on an unguarded game's Options. I couldn't unplug a pad here.

### F4. Stale `g_let_options_through` (minor, by reading the code)
This flag lets the game's Options show once for the walk. If the walk stops inside `OnDialogShown`, nothing clears the flag: `LogWalk` doesn't touch it, and `WalkFrame` returns early once the walk isn't running. That happens when another dialog shows while the walk waits for the game's Options. The player's next Options press then shows the game's own Options, live and unguarded. **Fix:** clear the flag in `LogWalk` whenever the walk is not running.

### F5. Help text "Press Back twice" (minor)
On a 360 pad, BACK is a button. It closes the layout screen, but the guard blocks it on the game's Options. A player who takes the text literally is left on that screen until they try B. **Fix:** either allow BACK there too, if the game treats it as B, or say "Press B twice".

### F6. Run Z would catch R1 coming back only in its basic form
- It sends D-pad only. The stick and trigger zeroing in `PadFilter` is untested, so a build without it would pass.
- It waits 3 s between the two Bs, so it can't catch F1.
- It never waits 60 s, so it can't catch F2.

## What held up
- **Main menu (run a):** Up, Left, left stick left and up, RT and A on the game's Options did nothing. B closed it with no `DG_YesNo`, the A meant for YES opened PC Settings, and there was no op 14 after the walk. The walk also worked a second time in a row.
- **Pause menu in level 1 (run c):** same result, and START was swallowed too.
- **B the instant the layout appears (run e):** the game took it and the guard behaved.
- **Filter scope:** the filter only differs from "allow everything" between the layout screen showing and the guard ending. Keyboard and mouse are merged into pad 0 before the guard runs, so they are filtered too. Only pad slot 0 is filtered, which matches the rest of the port: the PC Settings menu and the keyboard/mouse layer are slot-0 only as well.

## The merge (e740dd3)
Nothing was dropped or doubled. I compared each side's changes file by file, and only the seven conflict files differ, as expected:
- `PLAYTEST.md`, `settings_menu.cpp` and the logic test match exactly.
- There are no duplicate string keys.
- Both `TestGameOptionRows` and `TestReport` run.
- Suite runs: #41's run F became D, and the default list is `A I R L T C O P F N G H Y Z M W V K E D`.
- The Report row is on the Updates page. The disc-icon row is on Display, Windows only.

As the author notes, on Windows the Display page has one more row below Brightness. Suite runs that count rows on Display would be one row off on Windows, but the suites only run on Linux.

## Is "Profile1 is never written" still true?
Not on every path. It fails on F1 and F2, both shown in the game, and on F3 and F4 by reading the code. Two writes are expected:
- the new player's own first A, which creates the profile;
- the game's original Options screen when chosen as a setting, by design.

## Mutation tests
I made 30 changes to the guard logic and ran the unit tests against each.
- **Caught (most of them):**
  - the leave-press check;
  - "one press closes one screen";
  - the allowed buttons for each screen;
  - the timeout and its restart on the game's Options;
  - the proxy re-show;
  - another dialog ending the guard;
  - the "game's Options closed" Hide.
- **Survived:**
  - `>` changed to `>=` on the 1 s window and the 60 s timeout;
  - changes to the constants themselves, because the tests count frames from the same constants;
  - a player press while the walk waits for the layout screen, which is never tested;
  - two changes that make no difference to behaviour.

I did not run game-level mutation tests. That a build without the stick zeroing would pass Z follows from Z having no stick input (F6).

## Not checked
- **Keyboard:** the game window was never in the foreground. My log of the foreground window over each run never showed the game. The script's keys did nothing, and I did nothing to bring the window forward.
- **Pad disconnect** (F3) and **R4**, which needs someone to listen.

## Cleanup
- Lock released and scheduled task deleted.
- Worktree `D:\matt-hazard\wt-rv-onemenu2` removed. It had no changes: no commits or pushes. Its `game` junction was removed first, and `D:\matt-hazard\game` is intact.
- Run folder `D:\matt-hazard\run-rv-onemenu2` deleted.
