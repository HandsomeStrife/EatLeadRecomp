Reviewed: draft PR #43 (feat/one-settings-menu) at 13ad5c2, the Controller layout removal.

## Review of PR #43, Controller layout removal (feat/one-settings-menu at 13ad5c2)

**Verdict: merge.** The removal is complete and leaves nothing behind. The intercept held in a real Windows run from both menus, and the kept features are unchanged. My findings are all non-blocking hardening or test nits.

### What I ran
- **Build:** Windows Release build of 13ad5c2 with clang, SDK step skipped. It built clean.
- **Unit tests:** all 11 C++ tests pass. `toml_config_test.sh` failed with the same Windows-only `-fPIC` error the previous review saw; it isn't this PR. `sdk_version_check` passed.
- **One game run** under `pc.lock`, with all four of my own roots including `--app.config_file`, and `pause_on_focus_loss` off. The only input was the game's own autoplay script; nothing was sent to the desktop. The run was a new player: Options from the main menu twice, then level 1's pause menu, Options twice. Each open was held A, then B to close.
  - All four Options presses logged "opened (the game's Options)" and the ShowDialog was consumed.
  - After the first Options press there was no `DG_YesNo`, no `DG_ControllerLayout`, no read of options 0, 1 or 9, no gamma set and no op 14. The only op 14 was the new player's own profile creation, before the first Options.
  - The script finished with 0 failures, the level loaded, and there was no crash.
  - All 19 ShowDialog ops in the run had readable text.

### 1. Nothing is left behind: confirmed
- A search for `LayoutWalk`, `ClassifyHide`, `ClassifyDialog`, `OnDialogShown`, `OnDialogHidden`, `SetLayoutAvailable`, `kControllerLayout`, `layout_available` and `controller_layout` finds them only in notes and in tests that check they're gone.
- `game_options` no longer registers a pad filter, a frame callback or a map callback, and `OnOptionsRow` ignores Hide ops.
- The only pad filter left is the panel's own `MenuPadFilter`, which was there before this PR.
- Both strings are gone in all five languages. The new `TestStrings` check fails on any `row.` or `help.` string that no row uses.
- The helpers the walk used (`game_state::PressButtons`, `pad_inject`, `kbm::ShowsTitleSplash`) were not added by this PR and still have other users.
- The rewritten `OnOptionsRow` is equivalent to the old code minus the walk: it checks the PC Settings row first, then `DG_Options` only when the fallback is off.

### 2. The core promise
**The empty-text gap: keep it failing open; don't switch to fail-closed.**
- `OpText` comes back empty only when the printer function at vtable slot 0x60 doesn't resolve. Every ShowDialog op is the same class with the same vtable, so if it failed it would fail for every dialog, not just Options.
- Failing closed would then replace every dialog with PC Settings: the title splash, the pause menu, `DG_YesNo`, `DG_Difficulty` and the storage prompts. The game would be unplayable from the title screen, which is far worse than the risk it closes.
- In practice it doesn't happen: 19 of 19 show ops had text in my run, and the same was true in every earlier run.
- **Suggested hardening (non-blocking):**
  - log an error once when `OpText` comes back empty, so a failure is visible instead of silent;
  - optionally add a second check that doesn't need the text: compare the op's dialog reference (`op + 0x4C`) with that of `PcSettingsOp()`, which also targets `DG_Options`. Block only on that match.

**The 8-listener limit:** 4 are in use: quit, glyphs, resume (its two `AddListener` calls pass the same function, so they count once) and settings menu. That's fine. But `AddListener` drops a listener past 8 without a word, which would silently turn the intercept off. Suggest an error log or assert there (nit, not new in this PR).

**Shows that bypass the hook:**
- `eatlead_quit` calls the ShowDialog function directly, skipping the hook, but only for its own confirm boxes (`DG_YesNo`), never `DG_Options`.
- I searched the game data: the only `DG_Options`-like names are `DG_Options` and `DG_Options_Debug`. Nothing else ends or begins with that name.
- I found no other route to `DG_Options`.
- Open question, low priority and not from this PR: notes/menu-quit.md says the pause menu also opens `DG_Options_Debug` on a pad combo. It's a different dialog, so the intercept lets it through. Nobody has checked whether that combo works in the retail game or whether that screen can write the profile.

**Edge case (by design):** a player who turned on "Use the game's own Options screen" and reached PC Settings from the game's Options row, then turns the switch back off, comes back to the live Options screen with the port's settings active. They opted in to get there, so it's within the promise as worded. It might be worth one line in the notes.

### 3. The kept features: unchanged
Between 88e227e and 13ad5c2 the only edits to the kept code are the `OnOptionsRow` refactor and the removed row. These are untouched by the removal:
- the carry-over
- `Sanitize` and the option ranges
- the Audio page and the four volumes
- Brightness and the gamma override
- the one invert row
- the fallback
- the PR's link into the save-op hook (`AfterSaveOp`)

The test diff only drops the layout checks and adds "no Controller layout row on any page"; no assertion about a kept feature was removed. Suite run C in `quit_suite.sh` now runs on the fallback, so the game's own Controller Layout screen is still tested there.

### Mutation tests (on top of the author's 10)
I made 8 more changes to `ShowsGameOptions` and `DecideShow` and ran the unit test against each:
- **Caught (5):** uppercase letters no longer counted as part of a name; end of text counted as part of a name; empty text treated as Options; the name matched case-insensitively; the PC Settings row only opening when PC Settings holds the options.
- **Survived (3):**
  - digits no longer counted as part of a name (`DG_Options2` would match);
  - lowercase letters no longer counted (`DG_Optionsx` would match);
  - requiring a space or `(` before the name.

None of the three can matter with the real game data (only `DG_Options` and `DG_Options_Debug` exist), and the first two could only over-block. Optional nit: add `DG_Options2` and `DG_Optionsx` cases to `TestIntercept`.

### Cleanup
- Lock taken and released, and scheduled task `mh-rv-onemenu4` deleted.
- The `game` junction was removed before the worktree; `<work>\game` is intact.
- My detached worktree `wt-rv-onemenu4` was removed (no tracked changes; mutations were built from copies outside it) and my run folder `run-rv-onemenu4` was deleted.
- No commits or pushes.

**Left for Dan, all optional:** the error log on empty op text and the `op + 0x4C` check, the error log on listener overflow, the two extra test cases, and a look at `DG_Options_Debug`.
