# Tests

## Unit tests (no SDK, no game data, seconds)
```
port/tests/run_unit_tests.sh
```
Builds every `port/tests/*_test.cpp` against the header-only logic in `port/src` with `c++ -std=c++20` and runs it.
Exit code = number of failing test binaries. `cutscenes_logic_test.cpp` covers the cutscene skip state machine
(`eatlead_cutscenes_logic.h`): START alone never forces the skip, Y in the pause menu does, and the timeouts,
setting changes, hitches and hint rules from the feature/skips review; and the second playtest's rules: what counts as a
cutscene (`Classify`: QTEs and background dialogue never do), chains, auto-skip, and START where the game opens no pause menu. `autoplay_script_test.cpp` covers the autoplay
script parser and runner (fake backend and clock) and `frame_capture_test.cpp` the screenshot decode and PNG writer
(notes/autoplay.md). `script_rate_logic_test.cpp` covers which script reads of `UPDATES_PER_SEC` get the real rate
(`eatlead_script_rate_logic.h`): all 26 references in the game's data by their runtime owner and expression, e.g.
`CoverLeanStart`'s `6 / UPS` still gets 30 at 60 fps. `kbm_logic_test.cpp` covers the keyboard and mouse decisions (device switch, aim maths, the
gameplay-camera gate, the zoom carry), `cursor_logic_test.cpp` when the mouse pointer shows (a key or the controller
hides it, the mouse shows it, desk bumps and window moves don't, mouse look keeps it hidden, a pad held at rest
counts once) and `glyph_sheet_test.cpp` the button-prompt sheet (the 512x512 texture and its mips,
texel order, the fetch constant and its guard, drawing at 2x and not scaled up, labels); it needs `imstb_truetype.h` from the SDK's ImGui (`EATLEAD_IMGUI_DIR`, default the
submodule's `thirdparty/imgui`, or `<SDK prefix>/include`). A test that needs a port `.cpp` lists it on a
`// test-sources:` line.

## Autoplay scripts (any build, Linux or Windows)
`--eatlead.autoplay=<script>` drives the game from a text script with timed pad, key and mouse input, waits on log
lines, screenshots and quit (notes/autoplay.md). `port/tests/autoplay/example.txt` boots into a level and walks.

It then runs the `*_test.sh` scripts. `sdk_version_check_test.sh` configures `port/CMakeLists.txt` against fake SDK
prefixes and checks which SDK versions the build accepts (`port/cmake/EatleadSdkVersion.cmake`): the pinned base plus at
least our patch count, nothing else unless `EATLEAD_ALLOW_UNPATCHED_SDK=ON`. It needs CMake 3.25+ (`CMAKE=<path>` if the
one on `PATH` is older) and a C++ compiler. `toml_config_test.sh` guards toml++'s configuration: it is header only, and two
modes in one program corrupted its output and aborted the game (notes/bugs.md, I1). It checks that port files include toml++
only through `port/thirdparty/tomlplusplus/eatlead_toml.h`, which doesn't compile without `TOML_EXCEPTIONS=0`; that no source
sets a `TOML_` macro and no CMake file one other than `TOML_EXCEPTIONS=0`; and that `toml_binary_check.sh` refuses small
programs built with both modes, stripped, or loading a library that exports toml++.

`toml_binary_check.sh` is the check on what was built. On Linux it runs at the end of every full build of the game or the
launcher (`eatlead_toml_check`, from `port/cmake/EatleadTomlCheck.cmake`) on every executable and shared library the build
links: any `toml::vN::ex::` symbol (toml++ built with exceptions), no symbol table, or a loaded library exporting toml++
fails the build. It reads symbols with the nm CMake found (`CMAKE_NM`, llvm-nm with clang; plain `nm` if none), so binutils
isn't needed. Building one target alone (`--target eatlead`) skips it.

## Headless game tests (Linux, about 5 minutes)
Needs the Linux Release build (`port/out/build/linux-amd64/Release/eatlead`, see notes/codegen.md), Xvfb, and the
disc at `<repo>/game/disc` (or `EATLEAD_GAME_ROOT`). Logs go to `${EATLEAD_TEST_OUT:-/tmp/eatlead-tests}/<run>/all.log`.
```
port/tests/headless/skips_suite.sh          # all runs, or pass some of: A B C D E K H Q U V G
```
| Run | What it boots | Checks |
|-|-|-|
| A | defaults, 100 s | the four intro movies are skipped, Attract still plays, hooks run |
| B | `skip_intro=false` | the movies play; Legal (retail unskippable) is made skippable |
| C | both settings off | retail behaviour |
| D | new game into level 1 (`autoplay/skips_D.txt`: START, A x3, Intro skipped with A, each step waiting for the game), then START and Y in the opening cutscene | START pauses without skipping, CinematicSkip's gate stays shut until Y, Y closes the menu and skips with the game's own skip (windows bounded by the script's markers) |
| E | same (`autoplay/skips_E.txt`), Y without pausing | the cutscene is reached, nothing happens |
| K | run D on the keyboard only (`autoplay/skips_K.txt`: Return, Space, Escape, Q) | the skip prompts name the bound keys ("Space / Esc  Skip", "Q  Skip cutscene"), none names a pad button, and Q skips; D checks the pad prompt says Y |
| H | level 1 plays Lvl1_Close_cine_00, 01, 02 back to back where it plays its opening (`eatlead_cutscenes.debug_play_instead`), START and Y once in the first | the first skips with Y, the other two by themselves (chain), no second Y and no prompt after it, the chain ends when the player has control |
| Q | Lvl1_mid1_Cine_00, 01 and the QTE 02 back to back, Y once, then START, Y, B and START twice in the QTE | 01 skips by the chain, 02 is classified a QTE and ends the chain, nothing skips it and no prompt shows in it |
| U | `auto_skip_cutscenes=true`, new game into level 1 | the opening skips with no input and no prompt, the chain ends at the tutorial popup, which still shows |
| V | auto-skip on, the QTE played as the opening | not skipped, no prompt |
| G | VO_levelIntro with its skip byte off (a cinematic the game's own skip cannot run in) as the opening, START, Y, B, START twice | not taken for a cutscene, no prompt, nothing skips it |

```
port/tests/headless/flow_suite.sh           # all runs, or pass some of: L O F P T G
```
Each run is an autoplay script (`port/tests/autoplay/flow_*.txt`) that waits for every step and fakes the focus loss at
its point (`set eatlead_focus.debug_fake_focus_loss_s 1`); every run first checks that its script reached every step. L's load-time check measures wall time and needs an unloaded
machine; the others hold under CPU load.
| Run | What it boots | Checks |
|-|-|-|
| L | defaults, new game into level 1, focus lost in its opening cutscene | LoadingMapMinTime patched, the new-game map loads in under 1.5 s, save messages not held, focus loss in the level presses START and the game pauses |
| O | the three flow settings off | nothing patched, the load takes over 2 s, the 1 s save hold is back, no START |
| F | front end, focus lost after START | no START on the front end |
| P | the player pauses first, then focus is lost | no extra START (it would unpause) |
| T | the cutscene skipped (START, Y), focus lost on the tutorial popup that follows | no START on the popup |
| G | both tutorial popups dismissed, focus lost in gameplay | the player camera runs, START is pressed and the game pauses |

```
port/tests/headless/autoplay_suite.sh       # all runs, or pass some of: S Q
```
| Run | What it boots | Checks |
|-|-|-|
| S | a script waiting on `wait_for` for 10 minutes, SIGINT at 25 s | the game closes without being killed, the script is logged as stopped (review A1) |
| Q | `wait 3`, `quit` | exit code 0 |

```
port/tests/headless/resume_suite.sh         # all runs, or pass some of: V O N C T P B S Y
```
"Resume where you left off" (`eatlead.resume_on_launch`, notes/savestate.md 3). Needs `EATLEAD_RESUME_SEED`, a user folder
with a level 1 save (the `user` folder of a `flow_suite.sh G` run has one). The scripts press nothing while the walk runs.
| Run | What it boots | Checks |
|-|-|-|
| V | the seeded save, setting on | the walk goes through the game's own Continue and the saved level loads, never gives up |
| O | the seeded save, setting off | nothing pressed, no level loads |
| N | no save, setting on | "no save file", nothing pressed, no new game |
| C / T | the save damaged (random bytes / cut to 100 bytes) | YES is taken, nothing loads, the walk gives up, and the main menu still answers (A asks again to load the save) |
| P | the seed without its profile file (a new profile, save op 14) | the walk stops at op 14: no New Game difficulty screen, no level loads |
| B / S | BACK / Shift held from the start | bypassed, nothing pressed, no level loads |
| Y | a stick push on the load prompt | the walk is cancelled and never answers the prompt (no op 6), no level loads |

```
port/tests/headless/slots_suite.sh          # all runs, or pass some of: K N B D L X
```
Save slots (notes/save-slots.md). Unlike the other suites it runs the game the way a player's install does: no
`--app.user_root`, with `XDG_CONFIG_HOME` / `XDG_CACHE_HOME` pointing at one test player's folders, so the launcher settles
the slot. The save picker is answered by `--save_slots.debug_pick` (a slot number, or `new`), and the program restarts itself
into another slot, so the suite runs its own Xvfb (on a free display it picks itself, `-displayfd`, and only once that display answers) and waits for the
restarted copy too. Needs `EATLEAD_RESUME_SEED` (as
resume_suite.sh), standing in for the player's existing save. K, N and B build on each other.

Setting up `EATLEAD_RESUME_SEED` (resume_suite.sh too): it is a user folder whose
`B13EBABEBABEBABE/445007EB/00000001/Eat Lead/Profile1/Save1.sav` is a level 1 save. `flow_suite.sh G` leaves one, as its
run reaches level 1's gameplay. Copy it out first, since the next flow run starts that folder again:
```
port/tests/headless/flow_suite.sh G
cp -a "${EATLEAD_TEST_OUT:-/tmp/eatlead-tests}/G/user" ~/eatlead-seed
xxd -s 8 -l 8 -p ~/eatlead-seed/B13EBABEBABEBABE/445007EB/00000001/Eat\ Lead/Profile1/Save1.sav  # 342be9db1b25fc10
EATLEAD_RESUME_SEED=~/eatlead-seed port/tests/headless/slots_suite.sh
```
The suites only read the seed (they copy it into their own folders).
| Run | What it boots | Checks |
|-|-|-|
| K | the seed as `user\`, one slot, resume on | no picker; resume reads `user\` in place and continues it; backup 1 equals the seed byte for byte; nothing moved, no other slot made |
| N | "Switch save" asked, the picker makes a new slot | slot 2 is made empty, the program restarts into it and keeps it without asking; resume finds no save; the main menu's first item reads New (save op 14); slot 1's save untouched |
| B | "Switch save" asked on slot 2, the picker takes slot 1 | restarts into slot 1; Continue (resume's load prompt) and slot 1's level loads, never a new profile; slot 2 untouched |
| D | `--app.user_root` on the command line, "Switch save" asked | no picker, no restart; resume reads the given folder; the player's folders unchanged |
| L | a second copy on the slot a first copy is playing | the slot is in use, the picker refuses to play it, the second copy never loads the game |
| X | the seed with its save cut to 100 bytes and a good backup 1, one slot; four boots (`--save_slots.debug_notice` answers the notice) | X1: not backed up, backup 1 kept in `save-backups/before-damage/<date>` byte for byte, the notice shows with no picker, closing it closes the program without dismissing; X2: no second copy, the notice shows again, OK dismisses it, the game starts; X3: still damaged, no notice, the game starts (a notice would wait for a press); X4: the save put back, no notice, the kept copy stays |

The slot logic itself (folders, names, the lock, delete, the backups, the picker's pad, keyboard and mouse handling) is in
the launcher's unit tests, `port/launcher/tests/test_save_slots.cpp` and `test_slot_picker.cpp` (`ctest` in a standalone
build of `port/launcher`, see its CMakeLists.txt).

```
port/tests/headless/recomp_launcher_suite.sh   # all runs, or pass some of: N L B P R M F
```
Running under Recomp Launcher (notes/recomp-launcher.md). Like slots_suite.sh it runs an installed copy the way a player's
does (an `install.toml`, no `--title.game_root`), so the launcher's startup and updater run; each run gets a fresh copy of
the build as its program folder and fresh `XDG_*` folders, and `--updater.feed_url` points at a feed on disk. N runs first:
L reads the version from it.
| Run | What it boots | Checks |
|-|-|-|
| N | no variables | our updater runs at startup and its background check reads the feed (`.update/check.toml` written); logs and saves in the usual folders; no Recomp Launcher line |
| L | `RECOMPLAUNCHER=1`, `RECOMPLAUNCHER_DATA=<program>/recompdata`, `portable.txt` beside the exe, a failed-boot rollback and a cached update planted in `.update` | the title starts (no dialog holds it), "updater: off", no startup updater, rollback or background check; nothing in the program folder changes; no usual folders made; logs, saves and cache in the data folder |
| B | `RECOMPLAUNCHER=1` alone | the usual folders; updater off; the program folder unchanged |
| P | `RECOMPLAUNCHER=1` with `portable.txt`, as the release zip ships it | portable mode: saves and logs in the program folder; updater off, no `.update` made, no usual folders |
| R / M / F | `RECOMPLAUNCHER_DATA` relative / missing / a file | exit code 78 and the reason on stderr; nothing written in the program folder, no usual folders, no data folder made |

```
port/tests/headless/prompts_suite.sh        # all runs, or pass some of: K R O P E M X
```
K, R and O drive `port/tests/autoplay/prompts.txt` (Enter on the title; main menu: a pad press, a key, a pad press and a key
at once, Enter). Headless runs have no controller.
| Run | What it boots | Checks |
|-|-|-|
| K | default bindings | no controller is seen and the prompts show keys on the title before any input; Enter on the title presses START and the title takes it; the game's sheet is found, the port's 512x512 sheet is drawn from the bindings and allocated once, the sheet's fetch constant goes back to the game's on the pad and to ours on a key; Enter on the main menu takes the first item; the sheet as the GPU gets it is dumped (`eatlead_kbm.debug_dump_prompts`) at 512x512 |
| R | A on G and Enter, forward on I | the sheet is drawn with the rebound keys and differs from K's |
| O | `eatlead_kbm.prompt_icons=false` | the fetch constant is never changed, nothing is allocated |
| P | a controller faked (`eatlead_kbm.debug_fake_pad`), `autoplay/prompts_pad.txt` | the prompts stay on the game's sheet until the first key; Enter on the title still presses START |
| E | Enter moved to X, A on Space only, `autoplay/prompts_enter_rebound.txt` | Enter does not leave the title; Space does |
| M | new game into level 1 (`autoplay/prompts_pause.txt`, skips_D's path), START in the opening cutscene | Enter on the pause menu is A: it opens Options, presses no START and does not unpause (about 30 s longer) |
| X | keys only (`autoplay/prompts_back.txt`): Escape on the title, on the front end's Options, then in level 1's cutscene, Q in its pause menu | Escape is START on the title, B (back) on Options, which closes; New Game works after; in the level Escape is never B, pauses, and Q skips |

```
port/tests/headless/cursor_suite.sh         # all runs, or pass some of: F C D S G; needs xdotool
```
The mouse pointer (`eatlead_cursor`): autoplay's pad presses are the controller, and xdotool moves the X pointer and presses
keys on the suite's own Xvfb display, so mouse and keys take SDL's real path. Each `eatlead_cursor:` line gives what SDL shows
after the change.
| Run | What it boots | Checks |
|-|-|-|
| F | the title and main menu | the pointer starts shown; a pad press hides it, a two-pixel bump doesn't show it, moving the mouse does, a key hides it, the mouse shows it again |
| C | the title and main menu | the pad hides it, a left click shows it; the pad hides it again, the wheel shows it |
| D | the title and main menu | pulling a trigger hides it, the mouse shows it, the trigger left down doesn't hide it again (a pad that reads "in use" at rest), letting go does |
| S | PC Settings open (`debug_open_after_s`) | the pad hides it over the menu, the mouse shows it, the pad hides it again |
| G | level 1 gameplay (fov.txt's path) | the pad hid it; the mouse shows it and takes over (pointer locked); in mouse look a key hides it and the mouse never shows it (SDL keeps it hidden); Escape hides it, pauses, and once the SDK frees and shows the pointer it is hidden again |

```
port/tests/headless/fov_suite.sh            # V (fov=90) and D (default), both on autoplay/fov.txt; see notes/fov-subtitles.md
```

```
port/tests/headless/script_rate_suite.sh    # all runs, or pass some of: T S O
```
The game's scripts use `UPDATES_PER_SEC` (30 on the disc; notes/60fps.md section 9) two ways: 14 references count seconds in
updates and get the real rate, 12 turn a 30 Hz frame count into seconds and keep 30. The hook decides per reference from an
allow-list (owner path and expression). All three runs drive `autoplay/script_rate.txt` into level 1's opening cutscene with
`eatlead_debug.script_rate_census`, which logs every reference in memory with the value it gets: the suite checks the split
(13 of the .gam's 25 allow-listed, 14 of 26 in level 1), that `CHAR_Biped.CoverLeanStart` `6 / UPS`, the aim assist's
deadstick check and all three of the camera's `Reorient` references keep 30, and what the boss meter, slow motion and
level 1's music fade get. It then checks the value a
material fade at the cutscene's start reads, and reports its updates / `UPDATES_PER_SEC` per second of game time. That ratio
is fps / the value given (1.0 when the script gets the frame rate): a wiring check, not a timing of any countdown. It does not
depend on the machine's load.
| Run | What it boots | Checks |
|-|-|-|
| T | `eatlead.fps=30` | census split; everything gets 30; the fade gets 30, ratio 1.0 +-5% |
| S | 60 fps (default) | census split; the frames-to-seconds uses get 30, the boss meter and slow motion 60; the fade gets 60, ratio 1.0 |
| O | 60 fps, `eatlead_debug.script_rate_fix=false` | the disc's behaviour: everything gets 30, the fade's ratio is 2.0 |

```
port/tests/headless/vulkan_exit_suite.sh    # R then W; needs a Vulkan device (a GPU, or Mesa's lavapipe)
```
Unlike the others this runs the real Vulkan driver, since the stored pipeline list only exists there. R boots on a fresh
cache, which writes the list, and quits 5 s after the front end; W boots on the same cache, so the list is created at
startup, and quits the same way. Both must exit 0; W must create the list, write `warm.toml` and log no abort (I1).
It prints the Vulkan device it ran on (`VK_ICD_FILENAMES` picks one; on this server the default is the AMD GPU). On lavapipe
alone the game also aborts in its teardown after the quit, a separate open bug (notes/bugs.md, LP1). That abort is reported
`KNOWN` and not counted, but only when everything matches it: lavapipe, after the logged quit, a glibc heap error, the crash
stack in the SDK's Vulkan backend, and none of I1's signs (`bad_alloc`, `out of memory`, `terminate`).

```
port/tests/headless/display_type_suite.sh   # S then B; Mesa's lavapipe, about 8 minutes; see notes/brightness.md
```
Checks PC Settings > Display > Display type (`kernel.display_gamma_type`) on the real presented window. The autoplay
screenshot is taken before the gamma ramp, so the suite runs the Vulkan driver on lavapipe (`EATLEAD_VK_ICD` for another)
in its own Xvfb and grabs the window with ImageMagick's `import` 3 s after each `grab` marker (a GPU's present to Xvfb
grabs as black). S (`autoplay/display_type.txt`) waits 90 s for the title screen to fade in, then grabs it on TV, switches
to PC monitor with `set` as the menu row does, grabs, and switches back: mean luma about 50 for TV and 62 for PC monitor
(notes/brightness.md measured 50.1 and 62.0), back to TV within 2, and one ramp rebuild logged per change. B
(`autoplay/display_type_boot.txt`) boots with PC monitor: about 62 again, and no rebuild requested. Lavapipe's teardown
abort after the quit (LP1) shows as `Aborted` in the output and does not matter here. Needs the SDK with the setting.

`run_game.sh <label> <seconds> [args]` boots one headless run (`EATLEAD_EXE_DIR` picks another build; a game still
running `EATLEAD_KILL_AFTER_S`, default 60, after the SIGINT is killed, and the exit code goes to `<label>/exit_code`). `--eatlead_debug.pad_script="5:start,9:a,70:lt/240"` presses pad
buttons at those seconds after the first pad poll (`eatlead_pad_inject.cpp`); `lt`/`rt` are the triggers, `ls_up` and so on
the sticks, and `/polls` holds a press. The level path timings assume a fresh
user folder; `EATLEAD_SEED_USER` copies in an existing one.
