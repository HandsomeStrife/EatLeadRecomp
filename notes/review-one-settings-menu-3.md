> **Outcome:** in response to this review, the Controller layout row was removed from PR #43, with its walk into the
> game's Options, its input guard, its strings, tests and suite runs Y and Z (Dan's decision; notes/options-merge.md,
> "Third review"). A pad layout page of our own, which never opens the game's Options screen, comes in a later PR.

# Third review of PR #43 (feat/one-settings-menu at 88e227e)

**Verdict: not yet.** The guard does what it claims on the paths it was written for. But Profile1 can still be written: I reproduced R1 on Windows by a new, ordinary path (W1 below). There are also two soft-lock gaps, one of which hits every keyboard player on a level's pause menu.

## What I ran
- **Build:** Windows Release build of 88e227e with clang, skipping the SDK step (same SDK pin as main).
- **Unit tests:** all 11 C++ tests pass. `toml_config_test.sh` can't build on Windows (`-fPIC` is Linux-only); that isn't this PR. `sdk_version_check` passed.
- **Game runs:** five runs, one at a time under `pc.lock`, each with all four of my own roots including `--app.config_file`. Input came only from the game's scripted autoplay; I sent nothing to the desktop.

## Findings

### W1 (bug, blocks merge): a press during the walk leaves the live Options with no guard, and Profile1 gets written
- The walk stops when the player presses anything during its roughly 2 s of Downs, and also on its 5 s timeouts or when another dialog shows. The game's `DG_Options` has already been let through by then, and the guard never starts.
- **Run W reproduced it:** walk, then one Left 0.9 s after "the game's Options shows once". The log says "controller layout: stopped (the player pressed something)". Then Left ×4, B, `DG_YesNo`, A → **op 14, Profile1 written**. The script had 0 failures.
- **Fix:** once the walk's `DG_Options` has been let through (from the Downs step on), any stop should switch to the "only B on the game's Options" guard instead of switching off. If the layout screen shows late, the existing "shown again" branch already moves to the layout step.

### S1 (soft-lock for keyboard players, medium): on a level's pause menu only E gets out
- On a level, Esc is START and Backspace is BACK, and the guard drops both. Only E, the key bound to B, gets through.
- The help text says "Press B twice". The port's own panel shows Esc as the back key, so keyboard players have learned that Esc means back. Nothing tells them to press E, so in practice they are stuck.
- In the main menus it's fine: Esc becomes B there.
- There is also a side effect, seen in run P: the glyph feature's pad filter runs before the guard, so a START the guard drops still logs "Controller Layout left (button 0010)". In keyboard mode, Esc would therefore remove the keyboard controls panel while the pad picture stays.
- **Fix:** while the guard is on, turn START and BACK presses into B instead of dropping them. In keyboard mode, name the bound key in the help text.

### S2 (soft-lock, low likelihood): "B leads out of the main menu" is wrong
- The notes say that when a signal is missed, B on the main menu leads to the title screen. Run M shows it doesn't: two Bs on the main menu did nothing, and no title screen showed. The earlier kbm review found the same.
- So if the guard ever misses the Options closing, a main-menu player has only B, B does nothing, and the only way out is closing the window.
- One way that can happen: a dialog shown over the guarded screen that closes by itself, without a B. The candidates are `DG_MemCardWait` and `DG_SystemUIHandler` (shown around the SDK's own prompts). The counter for dialogs over the screen then stays up, and every later close is one screen behind.
- From the pause menu it recovers, because B resumes the game, which ends the guard.

### S3 (soft-lock, low likelihood on PC): prompts that need A
I went through the game's real prompts in `DG_Memcard` (eng `.loc`):
- storage device not available
- not enough space
- signed-in profile changed
- sign-in needed
- overwrite and load confirmations

All of them need A. The game's YES/NO box (`DG_YesNo`) has no back at all (notes/menu-quit.md), so with only B allowed, any of these over the guarded screens would be a hard lock.

On PC they only come from storage or sign-in events, which I don't expect during menus. The SDK's own message boxes take host input, not the filtered pad, going by the code. There is no controller-disconnected prompt in the game's text; unplugging hands slot 0 to the keyboard, which puts the player in S1.

**Fix:** while another dialog is over the screen, let every button through (that dialog has the focus, not Options), and count its close on any `<Initiator>.Hide(`, whether or not a B came first.

## Question 2: can the guard end while the game's Options is still open?
Nothing fired falsely in my runs:
- **Pause menu (run P):** the game stayed paused for the whole guard, including 70 s idle, and no map opened.
- **Main menu (run M):** 80 s idle on the game's Options brought no attract movie and no title screen.
- **Other dialogs' closes:** another dialog's `<Initiator>.Hide(` only counts if its Show was seen. A B that the game ignored stays armed until the next Initiator Hide. Together, those would end the guard early only if a dialog closed without its Show having been seen. I couldn't find one, so this is by reading the code only.

## Question 3: is "Profile1 is never written" true now?
No:
- **W1:** shown in the game.
- **The walk's 5 s timeouts and "another dialog during the walk":** the same code path, found by reading.

Apart from those, the only op 14 in my runs was the new player's own profile creation, which is expected. Every walk that reached the layout screen (M, P, C1) ended with no `DG_YesNo` and no op 14.

## Question 4: mutation tests
I made 23 changes to the guard logic and ran the unit tests against each. 10 were caught, and 6 make no difference to behaviour (duplicate resets in `Start`, `Stop` and `Enter`, the cap on counted dialogs, a narrower Hide match). These 6 survived, and each is a real gap:
- **M1:** B counted only when pressed on its own. If B and A go down in the same poll, the game takes the B but the guard wouldn't see it, and the guard sticks on.
- **M23:** a dialog over the screen that closes without a B. This is the S2 case, and nothing tests it.
- **M24:** a B pressed before a dialog appears is counted for that dialog.
- **M5:** a bare "Initiator" match instead of `<Initiator>`.
- **M3:** "the game is running" ending the walk itself, not just the guard.
- **M19:** the title screen showing during the walk is ignored.

At game level, removing `TakePlayerInput()` from the Hide hook (C1) **survived on Windows**. The Hide came 16 ms after the B, so a frame tick took the press first. Nothing tests the same-frame ordering that call exists for.

## Run results
| Run | What | Result |
|-|-|-|
| M | Main menu: layout, B, 80 s idle, every input including A, START, BACK, sticks and RT, then B, A, then B on the main menu | Guard held; no `DG_YesNo`, no op 14; main-menu B does nothing |
| P | Level 1 pause menu: the same, plus START and BACK on the layout screen | Guard held; stayed paused; B on the pause menu resumed afterwards |
| W | One Left during the walk's Downs | **R1: `DG_YesNo`, op 14** |
| C1 | Mutant build without `TakePlayerInput()` in the Hide hook | Survived |
| P (first try) | Started without the game-state log flag | Stopped by me after 24 s, no results |

Not checked: real keyboard input, because the game window was never in the foreground (the same as the second review).

## Before merging
1. Fix W1, with a unit test and a suite run like W: a press during the Downs, a change, B, A, then no op 14.
2. Fix S1 (START and BACK act as B while guarding, and the help text names the key in keyboard mode).
3. Harden S2 and S3 (all buttons while another dialog is over the screen; count its close without needing a B).
4. Correct the notes' "B on the main menu goes to the title".
5. Add tests for M1 and M23.

## Cleanup
Lock released and scheduled task deleted. The `game` junction was removed before the worktree, and `<work>\game` is intact. Worktree `<work>\wt-rv-onemenu3` and run folder `<work>\run-rv-onemenu3` are deleted. No commits or pushes; the C1 mutation was restored and the tree was clean before removal.
