# Review: PR #46 fix/cutscene-skip-chain (aa1e85a), 2026-12-11

Independent review. Nothing was committed or pushed. The one temporary source mutation was restored (`git status` clean).

## Verdict: merge

Nothing blocks the merge. The rule is sound, and every guard that could make a skip go too far is covered by a unit
test. One claim in the PR body and notes is wrong (finding 1); fix the text before or right after the merge. One race
is unproven either way (finding 2) and goes on the PC list.

## What was run (fresh build in this worktree, -j2, everything under `/tmp/eatlead-game.lock` and `timeout`)
- Build: clean, 0 warnings from port code.
- Unit tests (`run_unit_tests.sh`): all pass.
- Headless, one at a time: skips 57/57 PASS (A B C D E K H Q U V G), flow 27/27, prompts 42/42, settings_menu 85/85.
- QTE list checked against the disc by me. All 183 `.cin` files were searched for `StartDPrompt`, `StartOPrompt`,
  `StartFinalPrompt`, `Finish_Success`, `Finish_Failure`, `WaitForPlayerInput`, `InputWindow`, `Melee`, `Prompt`,
  `Button` and `Controller`. Exactly the 10 listed handles carry the prompt or input scripts. The other hits are
  `Load_Fail_Safechk` (3 files) and `LVL8_WallyMelee` (the UI card, as the notes say). Handles are
  language-independent: the per-language text is in `Cinematics/<lang>/<handle>.loc`, and the `.cin` is shared. So
  case, path and localised variants can't break the list.
- Settings: a config with `auto_skip_cutscenes = "banana"` logs "'banana' is not a boolean" and keeps Off. The opening
  played normally (run R). A missing key means the `REX_SETTING` default `false`. The row is in all five languages.

## Findings

### 1. The `DG_BossMelee` fallback does not protect a QTE from a chain or auto-skip (medium; text fix)
The PR body says "as a fallback, the DG_BossMelee prompt dialog also marks a cinematic as a QTE". The notes say
"unlisted QTEs are still caught by the DG_BossMelee dialog once their first prompt shows". That only holds for a manual
skip. A chain or auto-skip waives the minimum to 60 ticks, so it fast-forwards the cinematic about 0.1 s after it is
classified, long before the first prompt. **Mutation, run headless:** with `Lvl1_mid1_Cine_02` taken off the list, skips
run Q goes red 3/6. The log shows "skipping cinematic ... 9635A88BAF3F8323 (chain)", then "chain ended: the player
has control". The QTE was skipped outright. Its level flags are `F001`, so the game's own skip can run in it: the list
is the only thing that stops this.
Today this is a text problem only, because the list matches the disc content (above). Fix the PR body and qol-flow
notes so they say the list is what protects chains and auto-skip, and the dialog fallback only covers manual skips.
Optional: a disc-content check (a script that greps `Cinematics/*.cin` for the prompt and input names and compares the
result with `kQteCinematics`) that runs when the disc is present, so a future list edit can't drop one silently.

### 2. The second START can skip and also open the pause menu (unproven; PC check)
After a refusal (`pause_refused_`), the next START sets SkipPending at once. The request is dropped only when the world
tick sees the pause flag. If CinematicSkip runs between that pad poll and the frame the game raises its pause flag,
the fast-forward starts and the pause menu opens too. The unit harness models exactly this gap: in
`TestStartWithoutPause`, `fade`, `ForceSkip` is true for a frame before `paused` goes up, and the test resets
`forced` afterwards instead of asserting on it. The likely trigger is common: every cutscene fades in with pause
disabled, and players press START right at the start. That latches the verdict for the whole cutscene, so a later START
meant as "pause" is taken as "skip".
I tried twice headless to hit it (runs R and S: START at the cutscene's first frame, then START every 0.8 s). The game
paused on every START, so the race was not reached. The author's survey did not reach it either. The consequence is
mild either way: the skip runs the script to the end, so no story state is lost. The player gets the pause menu over a
skipped cutscene.
Safe fix if the PC shows it: make the second START prove itself the same way as the first. Watch it for the
500 ms / 8 ticks with no pause, then set SkipPending. Alternatively, let the refusal verdict expire after a few seconds
instead of lasting the whole cutscene.

### 3. A chain that runs into gameplay without the camera signal (low; PC check)
A chain ends after 1.5 s of `GameplayCameraActive()` (camera variable 9 written in the last 150 ms). Where the player
has control but that signal is missing, the chain lives on until the 10 s gap ends it. In that time the next cutscene
that starts is skipped. The signal can go missing in turret, sniper-zoom, vehicle or on-rails sections if their camera
script doesn't write variable 9, and in stalls over 150 ms (shader compiles on the first play). In those same
sections, a `VO_*` cinematic with the level in cinematic mode would be classed as a cutscene: prompt shown, and skipped
by a chain or auto-skip. The fast-forward then runs its whole script at once. The error is bounded at 10 s and only
reachable within that window, but it is not proven either way headless.

### 4. The game's own queued chain is not re-classified (low; PC check)
CinematicSkip's fast-forward loop continues into a queued cinematic (level flag 0x200000) without passing our gates
again. If any cutscene has a QTE queued behind it, the QTE is fast-forwarded with it, both by a manual Y skip (this was
already the case before this PR) and now by chains and auto-skip. I found no evidence that any QTE is queued rather than
script-started, but it was not checked.

### 5. Hook wiring with no test (low)
- `OnMapLoad` (a map load ends the chain): no headless run loads a map inside a chain, so removing the call in
  `EatleadCutscenePadPoll` would go unnoticed. The code is correct as read.
- `BlockSkip` in the two CinematicSkip hooks (the retail START skip blocked in a QTE): the QTE that run Q plays has
  `c4 = 0` (not retail-skippable), so Q cannot catch its removal. The code is correct as read. The only effect is for a
  QTE that is retail-skippable, if any exists.

### 6. Mutations of the logic (scratch copy, unit test)
I ran 26 mutations of `eatlead_cutscenes_logic.h`; 23 turned the unit test red. All 3 survivors make the chain end
**sooner**, which is the safe direction:
- B: control does not reset when the camera stops between cutscenes;
- Q: `OnSkipStarted` does not reset `control_since_` (redundant, because `UpdateChain` resets it on the next
  cutscene poll);
- X: a cutscene does not reset the gap and control timers.

X could use a test ("a long chain whose skips add up to more than 10 s keeps going"), but it is optional. Every guard
whose removal would skip too much was killed: QTE, movie, pause, gap and map end of the chain; the per-cutscene
verdict; the after-unpause window; the ticks requirement; `ForceSkip` limited to cutscenes; the Classify order; the
loading and skipping flags; and the one try per cutscene for auto-skip.

### 7. Nits
- `REX_HOOK_RAW(sub_8225F858)` (debug play list) now runs every frame for every player. Each frame it copies the
  `debug_play_instead` string and reads the level flags. It's cheap, but a `spec.empty()` check before anything else
  would make it free.
- At the start of every cutscene, the scene is logged as "background (gameplay camera running)" for about 150 ms,
  because the camera window lingers. It's harmless, but it doubles the log lines.

## Questions from the brief, answered
- **A chain skipping a fight not in the list:** possible only if the list is wrong (finding 1). The list matches the
  disc.
- **A playable section between cutscenes:** the chain ends after 1.5 s of control (run H). A playable gap shorter than
  that is skipped through. That is the design, and in practice it is a camera blip, not play.
- **Death or checkpoint reload:** the chain only exists after a skip and ends 1.5 s into control, so a death later in
  play starts with no chain. A reload that replays a cutscene inside the 10 s window is the only overlap, and skipping a
  replayed cutscene is harmless.
- **Save prompt:** the game pauses for it outside a cutscene, which ends the chain (run U shows this for the tutorial
  popup).
- **The chain surviving into gameplay:** bounded by 10 s, but see finding 3.
- **Does the game's own skip run the script to the end:** yes. Every chain or auto skip goes through CinematicSkip's
  fast-forward. Only its 1.5 s minimum is lowered, to 0.1 s. Q, H and U show the flags going 0x1F001 and then the
  manager clearing, the same as a manual skip.
- **Timers at 30 vs 60 fps, and while paused:** all of them are wall-clock (steady_clock) and don't depend on the frame
  rate. The refusal needs 8 world ticks and 500 ms, so 30 fps is still bound by the 500 ms. A pause outside a cutscene
  ends the chain. The SkipPending timeout needs both 3 s and 180 polls. Under 7 fps the 150 ms camera window drops
  out, which only lengthens a chain, up to 10 s (finding 3).
- **START twice:** finding 2. A START that opens a menu is never taken as a refusal (unit tests for latched, modal,
  slow, stalled and after-unpause; all mutations of these were killed).
- **Default and missing setting:** Off; a bad value stays Off.
- **Keyboard, mouse, pad:** everything works on the polled pad state after `pad_inject`, so keyboard Esc, Q and START
  map the same way (skips run K: keyboard only, passes). The mouse has no skip path of its own.

## To check on real hardware (Windows PC)
1. Press START during a cutscene's fade-in, then START again mid-cutscene. Does it pause, skip, or both (finding 2)?
2. Background dialogue in real play: level 1's `VO_levelIntro`, the sniper level's `VO_Sniper_Briefing` while scoped,
   and Wally's taunts. Check for no prompt and no skip, and that they still play out (finding 3).
3. A chain that ends in a turret, sniper or vehicle section. Check that the next cutscene within about 10 s is not
   skipped (finding 3).
4. Each QTE level (1 mid1 and mid2, 3 mid8 and the Sting boss, 4 Mid3, Mid3 boss and Mid5, the Tang final, and the
   sniper melee) with auto-skip on. Check that the fight plays and that the cutscene before it is skipped (findings 1
   and 4).
5. The end of a level with auto-skip on: the next level's opening must be skipped by auto-skip itself, not by a carried
   chain. With auto-skip off, a Y skip at a level's end must not skip the next level's opening (the map-load end).
6. The Settings menu Game row on pad, keyboard and mouse: it toggles, persists across a restart, and the default is Off.
