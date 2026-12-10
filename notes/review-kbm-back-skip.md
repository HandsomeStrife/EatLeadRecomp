# Review: PR #34 (fix/kbm-skip-prompt) and PR #35 (fix/kbm-menu-back)

Reviewer worktrees (local only, nothing pushed):
- rv-kbm-skip: #34 at a2d472b.
- rv-kbm-back: #35 at 1b1bfb5.
- rv-kbm-both: main bd5eff2 with both branches merged.

All three are Linux Release builds; each build exited 0.

## Merge check

- Both branches are based on 755457d.
- Merging them into main bd5eff2, in either order, gives no conflicts. Both touch nearby code in eatlead_kbm*.cpp, and git auto-merged eatlead_strings.cpp (main has five new lines there since the base).
- The merged tree builds.
- run_unit_tests.sh passes on the skip build, the back build and the merged build (10/10 binaries).

## PR #35: Esc presses B in front-end menus

How it works (eatlead_kbm.cpp BuildFrame and FrontEndBack in eatlead_kbm_logic.h):
- When the keyboard START keys (default Escape) go down in the front-end map, they press B instead of START.
- The exceptions are the title (splash shown and paused) and a playing movie.
- The choice is latched when the key goes down and kept until it is released.
- Only the KBM frame (`frame.keys`) changes. A physical pad's buttons are never touched, so pad users are unaffected (checked in the code: the non-KBM branch resets the latch and does nothing else).

### Every front-end screen I could reach, Esc on the merged build

The main menu in this build has four rows: New Game, Options, Credits and Quit Game.

| Screen | Esc does | Verdict |
|---|---|---|
| Title (DG_Splash) | START, unchanged (TitleStart) | ok |
| Main menu | B: nothing happens, no title, no prompt | harmless |
| Difficulty (New Game) | B: closes back to the main menu | ok, this is the point of the PR |
| Options and its sub-pages | B: closes | ok |
| Credits | B: closes | ok |
| Quit Game confirmation (DG_YesNo, defaults to YES) | B: nothing; the box stays open on YES (same as E, Backspace and Esc-as-START without #35) | pre-existing, see Q1 | see Q1 |
| New Game with a save in the profile (seeded user) | goes straight to Difficulty; no overwrite prompt appeared | ok |
| Select Map | not reachable from this menu | not tested |

The in-level pause and the Esc-then-Q skip are unchanged:
- InFrontEndMap() is false in a level, so Esc stays START there.
- The prompts suite run X and the skips suite run K pass on the merged build (I ran prompts_suite X and skips_suite D K on the merged build: 22/22 PASS, 0 failures).

### Findings

- **Q1. Quit box (decides the "guard worse than the hole" question).** Two probe runs:
  - the #34-only build: open the box, press E (B), then Return;
  - the merged build: open the box, press Esc (now B), then Return.

  Both log "main menu confirmation shown" and then nothing on the back key: no hide and no "answered NO". On both, the following Return logs "quit to desktop requested" and the game exits.

  So B does not close the stock DG_YesNo; it stays open with YES highlighted. #35 does not change this, since before it Esc was START, and START was ignored there as well. **#35 adds no hazard, so this does not block it.** It is a real pre-existing trap in the quit feature, though: a player presses Esc or B to cancel, sees nothing happen, presses Return or Space, and the game quits. It also contradicts notes/menu-quit.md ("NO or B closes the box").

  Recommend a follow-up on eatlead_quit, not on these PRs: either default the box to NO, or map B on that box to the NO op. The probe script is scratchpad/kbmback/probeEscape.txt (logs cleaned up after the review).

- **R1. A key bound to both START and A presses A and B together in the front end (minor, not blocking).** For example, `start=Escape,Return` with the default A keys (`Space,Return`). FrontEndBack only removes START, so Return would send A|B in menus. That is unlikely, and it is a self-inflicted rebind. Rebinding START to another key works: the remap follows whatever keys are bound to START, since it reads the START bit and not a scan code. Rebinding B has no effect on the remap.

- **T1. The movie exception is not covered headless.** The PR says so itself. No suite script reaches an attract movie, so dropping `!MoviePlaying()` would survive. I judged that by reading the code; I did not run that mutation. Nothing is broken today, but nothing guards against a regression.

- **T2. Mutation testing was not run.** The manager asked me to wrap up first. These are planned but not executed:
  - no remap;
  - no latch;
  - START kept as well as B;
  - dropping `!title_up` or `InFrontEndMap`;
  - for #34: `PromptKeys{}`.

  By reading the code, TestFrontEndBack covers the latch and the remap, and run X covers Difficulty and Options. This is unverified until the mutations are run.

## PR #34: skip prompts built from the player's bindings

What it does:
- PromptText builds the prompt from `settings_menu::PromptKey` (that is, ButtonLabel), in five languages.
- It shows the pad letter when the prompts want the pad, and otherwise the first key bound.
- ShowPrompt logs the text whenever it changes, so the headless run K checks it.

### Findings

- **P1. The ImGui dialog path is not tested (not blocking).** Headless runs only exercise the log text. The dialog recomputes the text every frame through the same PromptTextNow, so a mutation that only touches the dialog would survive. One look at it on Windows is enough.
- **P2. An unbound START or Y falls back to the pad letter (not blocking).** That is acceptable: there is no key to name. It is worth a line in notes/kbm.md.
- **P3. `g_logged_text` is an unsynchronised std::string.** All three ShowPrompt call sites (the pad-poll hook, the CinematicSkip hook and the PlayMovie frame hook) run on the game thread, so this is fine as written. A comment saying "game thread only" would help.
- **D1. notes/kbm.md 7.3 still says "Q/E to LB/RB".** By default lb has no key and Q is Y. This is a doc nit.

Own runs on the merged build:
- **The PR's suites.** skips_suite D K and prompts_suite X all pass (0 failures). The K log shows "Space / Esc  Skip", "Esc, then Q  Skip cutscene" and "Q  Skip cutscene", all on one thread.
- **Rebind** (`--eatlead_keys.y=G --eatlead_keys.start=F1,Escape`).
  - The movie prompt reads **"Space / F1  Skip"**, so the START rebind is followed: it names the first START key, F1.
  - My script then fell out of step in the front end (the attract movie played during my menu presses, and New Game never started; 2 autoplay failures). Because of that, the pause-menu "G  Skip cutscene" line was not reached. That is a fault in my script, not in the PR. The Y rebind goes through the same PromptKey/ButtonLabel path, and the unit test TestPromptNamesThePlayersButtons covers it.
- **Not run: a pad attached in the middle of a cutscene.** The script is ready at scratchpad/kbmback/skips_K_padswitch.txt. By the code, PromptsWantKbm() is read on every poll and ShowPrompt relogs whenever the text changes, so the prompt should switch to "Y  Skip cutscene" on the next poll. This is unverified.

## Verdicts

- **#34: **merge.** The prompts are correct for the defaults and follow a START rebind, and the suites pass. P1, P2, P3 and D1 are follow-ups. Do one look at the dialog on Windows before release.**
- **#35: **merge.** On every reachable front-end screen, Esc-as-B either closes the screen or does nothing. It changes nothing in levels or on the title, and pad input is untouched. The quit-box trap (Q1) is pre-existing and needs its own fix in eatlead_quit. R1 and T1 are minor, and T2 (mutations) was not run.**
