# Re-review: PR #44, the mouse pointer hides on the controller (2026-12-11)

Branch `fix/cursor-hides-on-pad` at 7bc3657, reviewed in `/srv/apps/matt-hazard-wt/rv-cursor2`, read only. Focus: the
fix commit 7bc3657 (`PadUse`: only a change on the pad hides the pointer; suite runs C and D). Linux Release build
against sdk-shared-2, fresh build dir, -j2, one game at a time under `/tmp/eatlead-game.lock`. Dan's PC not touched.

**Verdict: merge.** The fix does what finding 2 asked. I found no way for a player who really switches to the pad
to keep the pointer, and no way for a resting pad to hide it again while the mouse is used. The exceptions are
two rare hardware cases (findings 2 and 3 below). Everything I found is low or a note. Earlier findings are all
fixed or written down in `notes/cursor.md`.

## What I ran
- Unit tests (`run_unit_tests.sh`): all 11 pass, `cursor_logic_test` included. Build: 0 warnings from port code
  (the one warning is miniz's usual pragma message).
- `cursor_suite.sh F C D S G`: **30/30, 0 failures**.
- `prompts_suite.sh`: first run 36 passes and 6 failures (K 2, X 4), load average about 20. In both K and X a
  `key Return` on the main menu never reached the game (no `element (A) down`), so `DG_MemCardWait` didn't come.
  Run R uses the same script and got through the same Return. 7bc3657 touches no key path: the pad filter's
  `PadUse` call comes before the keys are merged in. A re-run of **K and X passed 24/24** (load about 15). This
  is the known K/R/X flake under load (notes/review-kbm-prompts.md T3/T5), not this PR.

## Mutation tests
All restored exactly (`git diff` clean) and rebuilt before the suites above.
- **`PadUse` in the unit test** (mutated header copies in a scratch include dir, the repo untouched): six
  mutants, **all red**:
  - a held button counts (`buttons != 0`), 2 FAIL
  - the rest point moved every poll (a per-poll threshold), 1 FAIL
  - the rest point never moved, 102 FAIL
  - the first reading counts, 1 FAIL
  - one threshold for sticks and triggers, 2 FAIL
  - triggers ignored, 2 FAIL
- **The game's pad filter back on the old level rule** (`IsPadInUse(g_previous_pad, pad)` in place of
  `g_pad_use.Update(...)` in `eatlead_kbm.cpp`), then run D: **3 failures** ("the script ran", "the mouse shows
  it with the trigger still down", "letting go is a change"). So run D does guard finding 2 end to end.
- I didn't re-mutate the click/wheel watch. Run C is the same text the first review used to catch that mutation,
  and it passes here.
- The launcher hooks (save picker, damage notice, shader screen) still have no headless pad coverage. They go on
  the Windows list.

## The brief's questions
- **Fails to hide on a real switch?** No for any normal use:
  - **Buttons and the d-pad:** any newly pressed button hides it (the d-pad is buttons).
  - **Sticks:** a stick moved a tenth from where it last counted hides it, and so does a trigger moved 30. That
    is *more* sensitive than the old quarter-deflection level.
  - **Small nudges:** a nudge under a tenth doesn't hide it. A nudge that small doesn't move the menus either.
- **The "last counted" baseline:** it isn't reset by a mouse move or a focus change, and it doesn't need to be.
  A held or drifted pad stays where it is, and any real use moves a button or an axis. Side effect: finding 1.
- **Pad reconnect:** readings from a disconnected pad are skipped (`!connected` returns first), and the baseline
  survives. A newly plugged pad whose rest differs from the old one's hides the pointer once. That's harmless:
  plugging a pad in is switching to it.
- **A second pad:** in the game only user 0 is read (`user != 0` returns). That's unchanged from before, the same
  for the prompts, and the game only plays pad 0. The save picker, damage notice and shader screen read all four
  users, and so does their navigation. See finding 2 for the picker.
- **Stays hidden while the mouse is used?** No for a normal pad. A held trigger, a drifted stick or a held button
  counts once (unit tests; run D end to end). The exceptions are findings 2 and 3.
- **30 vs 60 fps, per frame vs per poll:** the travel is measured from the last counted rest point, not from the
  previous poll, so poll rate and frame rate don't matter. A slow push counts every tenth
  (`TestPadUseSlowStick`), and the per-poll mutant goes red. The game polls 60/s per user here (the `polls 60/...`
  log). Note that the *prompts'* `IsPadInUse` is still per poll, as before. So a very slow stick push under a
  quarter hides the pointer but may leave the prompts on the keyboard. In menus that's fine, and in gameplay
  mouse look keeps the pointer hidden anyway.
- **The three paths agree:** each counts a change on exactly the inputs that screen reads:
  - **The game:** button edges, both sticks, both triggers.
  - **The save picker:** `TakePadPresses` edges, plus button edges and the left stick from `PadUse`. Triggers and
    the right stick are ignored, and the picker doesn't use them.
  - **The damage notice:** `TakePadPresses` edges only, as before.
  - **"Preparing shaders":** button edges only. It is driven by buttons.
- **Prompts still switch as before:** `IsPadInUse` / `g_switch.OnPadInput` are untouched, and K/R/P/E/M/X/O pass
  (K and X on the re-run, above).
- **Earlier findings:** 1 is fixed (run C, plus run D for 2, both in the README table and the suite's usage). 2 is
  fixed (`PadUse`). 3 and 4 are under "Left as is" in `notes/cursor.md`, with this review's Windows checks.

## Findings

### 1. (Low) Letting go of a stick or trigger counts as using the pad
`PadUse` counts axis travel in either direction, so a stick or trigger *returning* to rest is a use. Releasing a
button isn't. Run D asserts this on purpose ("letting go is a change: hidden"). The case where it shows: the
player holds a trigger or a stick (or a thumb rests on one), picks up the mouse and moves it, so the pointer
shows. When they then let go of the pad, the pointer hides. The next 4 px of mouse movement brings it back. It's a
flicker, only in the menus (gameplay with the mouse is mouse look). It is not a stuck state. I'd leave it. If
wanted: count an axis only when it moves *away* from the centre (`|new| > |rest|`), and still re-base the rest
point on every move.

### 2. (Low, rare) The save picker merges every pad's left stick into one reading
`RunSlotPicker` takes the user with the largest `|thumb_lx|` / `|thumb_ly|`. Suppose two pads are connected and
both drift by similar amounts in opposite directions (say +5000 and -5000, with noise). The merged value can then
flip sign from poll to poll, which is 10000 of "travel", so the pointer hides again over the picker after every
mouse move. That needs two drifting pads, so it's rare, and it's limited to the picker. If wanted, keep a `PadUse`
per user there (four of them, as the game's single-user path effectively does).

### 3. (Low, rare) A stick whose noise is wider than a tenth still re-hides
The rest point snaps to each counted reading. A worn stick whose jitter spans more than 3277 (a tenth) will
sooner or later read a tenth away from its last snapshot and hide the pointer again. The pointer is then mostly
hidden for that player while they use the mouse. XInput's own dead zones are 7849 / 8689, so a pad Microsoft
calls "within dead zone" can jitter that much. Ordinary pads jitter by 1 to 2%, well under this. Not worth
changing without a report. The lever, if one comes: ignore stick travel while both the rest point and the reading
are inside the XInput dead zone.

### 4. (Note, test) Run D's "doesn't hide it again" passes vacuously if the mouse never shows it
`window_lacks` passed under the mutation too, because the pointer was never shown, so there was nothing to hide
again. The paired `window_has` ("the mouse shows it with the trigger still down") went red, so the run still
fails as it should. No change needed.

### 5. (Note) `PadUse` assumes one polling thread, like `g_previous_pad`
`g_pad_use` isn't synchronised. That's the same assumption the file already makes for `g_previous_pad` ("polling
thread"), so nothing new.

## Needs a Windows check (things to feel on real hardware)
The PR's list in `notes/cursor.md` plus the first review's, and from this round:
- An Xbox pad, in the title, main menu, pause menu and PC Settings:
  - one d-pad press hides the pointer
  - a gentle stick push (about a third) hides it
  - a trigger pull hides it
  - a 4 px mouse move, a click or the wheel brings it back each time
- Hold a trigger (or rest a thumb on a stick) and move the mouse. Check that the pointer stays shown while the pad
  is still held. Then let go: a hide is expected (finding 1). Note whether it feels wrong.
- Save picker: the pad hides it (the d-pad, then the left stick alone), and the mouse brings it back. If a second
  pad is around, leave it plugged in and idle, and check that the pointer stays shown while the mouse is used.
- "Preparing shaders" and the damage notice: a pad button hides it, the mouse brings it back.
- Unplug the pad and plug it back in (or switch it off and on) with the mouse in use. At most one hide, at the
  reconnect, and the mouse brings it back.
- If any pad on hand has a drifting stick: menus with the mouse, and the pointer must stay usable.

## Clean-up
Build dir, generated code, the `game` symlink, unit test binaries, mutation copies and all run outputs deleted.
This file is the only change in the worktree. No commits, no pushes.
