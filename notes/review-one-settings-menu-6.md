Reviewed the merge of main into feat/one-settings-menu (merge commit d14149f).

# Review of merge d14149f (draft PR #43, feat/one-settings-menu)

**Verdict: merge**, once your Linux suites are green. All five conflicts are resolved correctly and I found no clash between the two sides. `origin/main` is still at fe6f08b, so the merge is current.

## 1. Conflict hunks
I redid the merge with `git show --remerge-diff`. The only hand edits are the five conflicts, plus two added review notes. A line-by-line check also showed every line either side added is still there, apart from the two `CMakeLists.txt` lines that were regrouped.

| File | Result |
|---|---|
| `port/CMakeLists.txt` | `game_options`, `cursor` and `script_rate` are all built |
| `eatlead_kbm.cpp` | both sides' includes are kept |
| `eatlead_settings_menu_rows.cpp` | `GameOption` and `ForUpdater` are both complete, with the closing brace the conflict had split restored |
| `main.cpp` | both settings groups are registered |
| `settings_menu_suite.sh` | `DOWN 7` is right (section 3) |

**The author's three claims are true:**
- **Dialog listeners:** 5 of 8 are used (quit, glyphs, resume, cutscenes, settings menu).
- **Pad filters:** 6 of 8 are used.
- **Hooks:** no game function or mid-function address is hooked twice.

## 2. Clashes outside the conflicts: none found
- **Options intercept vs the cutscene/QTE listener:** order doesn't matter. Every listener sees every ShowDialog, even one that has been consumed, and the cutscene listener never consumes any.
- **Pad input:** PC Settings strips the pad before the cutscene code reads it, so Y and B in the panel can't trigger a skip.
- **#43's world-tick hook vs #46's:** #46 hooks inside the function that #43 wraps, so both run. The game's skip mutes through a separate global value, not the volume buses #43 sets.
- **Settings writes vs #45 and #48:**
  - #45 only adds debug settings.
  - #48's "Reset leaves the updater's settings alone" rule is intact.
  - The carry-over and config saves use whatever config path is in force, so they should follow #48's data folder. I read that in the code but didn't run it.
- **Cursor vs pad and mouse:** both sets of changes are in `eatlead_kbm.cpp` and don't overlap.
- **Row counts in every headless suite:** I recounted all of `settings_menu_suite.sh` (A, I, R, L, C, G, H1, W, V, K, E, D) against the merged list, and all are right. Run A's `DOWN 5` to "Faster saves" correctly includes the new auto-skip row. `cursor_suite.sh` and `quit_suite.sh` run C don't depend on the changed rows. No other suite walks PC Settings by count.

## 3. Run W's `DOWN 7`: correct
The Game page is now: language 0, skip intro 1, skippable 2, auto-skip 3, faster loads 4, faster saves 5, pause on focus loss 6, **controller in the background 7**, resume 8. In the real game, seven DOWNs and A changed `hid.sdl.background_events`.

## 4. On this PC
- **Build:** the Release build succeeded (SDK step skipped).
- **Unit tests:** all 13 C++ tests and the SDK version check pass. `toml_config_test.sh` fails with the known Windows-only `-fPIC` error, which isn't from this merge.
- **Game run:** one run with auto-skip on. It exited 0 with no script failures and no crash:
  - Two level-1 cutscenes skipped by themselves (one auto, one chained). The QTE then ended the chain and was not skipped.
  - Options opened PC Settings from the pause menu, once during the QTE and twice in gameplay. The game's own Options never showed, and its row was still focused afterwards.
  - Y in the panel during the QTE only reset the row.
  - The volume change applied on resume, and the game then read invert as -1.
  - The carry-over ran once, and the slow-motion script read 60.

**Not covered:** I reached the QTE with the debug play list at the start of level 1, not at its real place. Its button prompts (`DG_BossMelee`) never appeared, so the prompt detection and the prompt meter's speed weren't exercised.

## Small points (none blocking)
1. `game_options::OpText` and #46's `dialog_ops::PrintOp` are now the same function twice. One could go in a later cleanup.
2. **From #46, seen in the code only:** turning auto-skip on while paused in a cutscene probably won't skip that cutscene, because the request times out after 3 s while still paused. The "Y  Skip cutscene" hint can also stay up while PC Settings is open, where Y means "reset row".

## Clean-up
My worktree, run folder, scheduled task and slot lock are gone, and `D:\matt-hazard\game` is intact. I made no commits or pushes and sent no desktop input. Dan has nothing to decide.
