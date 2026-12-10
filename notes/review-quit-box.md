# Review: PR #36 (fix/quit-box-cancel): B and Esc answer NO on the quit boxes

Reviewer worktree: rv-quitbox, branch 5bfb45d merged with origin/main 46c242d (PR #34 and #35), local only,
nothing pushed. Linux Release build on a fresh build dir. Dan's PC not used.

**Verdict: merge.** I could not make B or Esc answer YES. Nothing leaks into the menu behind. Every suite
passes on the merged tree. One hardening idea and two small notes below, none blocking.

## Merge and build
- The merge with main (#34, #35) is clean, with no conflicts.
- The build exits 0. run_unit_tests.sh passes.
- Suites on the merged build: prompts, skips, flow, settings_menu and vulkan_exit (RADV) all have 0 failures.
- quit_suite: 15 runs, 0 failures. N and W failed once at load average 60 and passed on a rerun at load 14:
  - N answered NO correctly. Only its exit code was wrong (5 at SIGINT, a GPU and xvfb teardown error).
  - In W, the keyboard Return that opens the box was lost. See note 3.

## Q1: can B or Esc answer YES?
How it works: the PR only ever sends A while its tracked focus says NO. The tracked focus is the box's own switch
handler counted as toggles.

Attack runs. Each used an autoplay script, so the input goes through the pad filters. Each ended with two extra B
presses, so a hidden desync would show up as a quit. None quit.

| Attack | Result |
|---|---|
| Left and B on the same poll (Left held, B tapped) | Left ignored, A answers NO |
| Right and B on the same poll | A answers NO |
| Left (30 ms), then B 60 ms later | Right, then A: NO |
| Left held 1.5 s (10 auto-repeat toggles), then B while still held | tracking stayed in step, A on NO |
| Up, then Down on the box | no focus move and no toggle; B answers NO |
| Three B taps, 30 ms each | one NO; the other two go to the main menu (no effect) |
| Stick flick between B taps | NO; the box stays shut |
| A, then B at once (B while the box opens) | NO; reopens and closes fine |
| B held from before the box opened, released, Left, B | the held B is ignored; then Right, A: NO |
| Keyboard: Esc on NO, Left then Esc (main menu) | NO both times |
| Pause Restart box: Left and B on the same poll | NO; the level is not restarted |

Things I checked in the code rather than with runs:
- **Mouse.** In menus the pointer is free and nothing moves menu focus on hover, so the mouse cannot desync the
  tracking.
- **Language.** Boxes are recognised by op positions, not text, so the language makes no difference.
- **Box defaults.** Only boxes that open on NO are tracked. When the pause op is not known (`g_pause_confirm == 0`),
  the main menu box falls back to the game's own op (opens on YES, B does nothing), which is the safe way to fail.
- **Another box on top.** Any other show untracks the box, so B goes back to doing nothing (safe).
- **Map loads** untrack the box.

**Mutation tests** (quit_suite K, X and R; the source was restored byte-identical and rebuilt):
1. The toggle tracking frozen (focus always "NO"): K, X and R fail, and K and X quit the game. This confirms the
   tracking is the safety. If it is ever wrong, B quits.
2. The on-NO choice and the kPressA recheck both removed: K, X and R fail, and K and X quit.
3. Only the kPressA recheck removed: survives. This is a fail-safe guard that cannot be reached headless.

**Hardening (optional, not blocking).** While a synthesised sequence is running (kRight, kWaitForNo, kPressA), only
B is masked. The player's d-pad and stick still pass through. If a direction and the synthesised A reach the game in
an order the tracking did not see, the A could land on YES. I could not make this happen: on the same poll A wins,
and a held auto-repeat stayed in step. It costs about two lines to also clear the d-pad bits and the left stick
(`lx`, `ly`) in those states. That closes the window outright and does not depend on the game's per-frame order.

## Q2: do the synthesised presses leak into the menu after the box closes?
No.
- In every run the box opened exactly as often as the script opened it. The synthesised A never reopened Quit Game.
- R and the Restart run stay paused after NO.
- B stays masked until it is released (the held-B run confirms this).
- In the Restart run, a later real B unpaused the level, as the pause menu's own B should.

## Q3: Esc on all these boxes (with #35)
- **Main menu Quit Game:** Esc answers NO from NO, and from YES (Right, then A).
- **Pause boxes (Quit to Desktop, Quit, Restart):** Esc does nothing. The box stays open and the level stays paused.
  This is #35's design: in levels Esc stays START. The keyboard B there is E, which answers NO. Not a regression, but
  the brief's "Esc closes the pause boxes" is not true. A keyboard player who presses Esc on a pause confirmation sees
  nothing happen. Worth a follow-up if Dan wants Esc to act as back on a DG_YesNo opened from pause.

## Notes
1. Restart and pause Quit are now tracked. Both were already NO by default, so the only change there is that B now
   works.
2. The PR body's "Esc itself: not covered" is now covered by the main menu runs above.
3. quit_suite W (new in this PR) sends single `key` presses with no retry. It failed once on a loaded machine because
   the Return that opens the box was lost. `press_until`, or a `key Return` retry, would make it robust. Minor test
   fragility, not a product bug.
