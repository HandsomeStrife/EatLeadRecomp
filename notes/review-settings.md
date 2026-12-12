# Review: fix/settings-exit-double-free at 20f3924 (2026-12-08)

**Scope:**
- `TOML_EXCEPTIONS=0` on `eatlead_common`, `eatlead_launcher_core` and `eatlead-launcher-tests`
- the settings menu's read-back through `parse_result`
- `port/tests/toml_config_test.sh`
- `port/tests/headless/vulkan_exit_suite.sh`
- the notes/bugs.md entry

**Method:**
- Read the diff. Mapped every port file that includes toml++ to its target.
- Checked how the SDK builds and exposes toml++: its sources, its installed headers, and the `.so` and `.a` symbol tables of the
  shared install 306e250.
- Checked which toml++ modes end up in the game binary, by toml++ 3.4's ABI namespaces (`toml::v3::ex::` / `noex::`).
- 10 mutations of `toml_config_test.sh` on a scratch export.
- Built 20f3924 and main `52b3ff1` in my scratch clone (-j4), and ran `vulkan_exit_suite.sh` on RADV (this server's AMD GPU) and on
  lavapipe.
- Port unit tests: all pass, `toml_config_test` included.
- Scratch deleted afterwards. No worktree touched (the author's build was only run, with output in my scratch), Dan's PC not touched.

## The fix works, on the driver that matters
| Build | Device | Runs | Result |
|-|-|-|-|
| main 52b3ff1 | RADV | 2 | **6/6 checks FAIL** each time: `uncaught std::bad_alloc`, exit 134, no list, no warm.toml |
| 20f3924 (my build) | RADV | 1 | 0 failures, 50 pipelines created, warm.toml written |
| 20f3924 (author's build) | RADV | 2 | 0 failures |

- The binaries show why:
  - main mixes **8 `toml::v3::ex::` and 30 `noex::` symbols**.
  - Both 20f3924 builds have **42 `noex::` and no `ex::`**.
- The `parse_result` read-back is the right no-exceptions form, with the same warning and early return on a parse failure.

## Can any TU still see toml++ with exceptions on? Not in this binary
- **Port sources:** the seven files that include toml++ all belong to the three targets that now define `TOML_EXCEPTIONS=0`. The six
  launcher files' own `#define TOML_EXCEPTIONS 0` is the same token, so there's no redefinition.
- **SDK headers:** none of the installed `rex/` headers includes toml++. `path_settings.h` only names a `.toml` file in a string.
- **SDK libraries:**
  - The SDK compiles toml++ **with exceptions on** (`settings/toml.cpp` uses try/catch) in rexbase, rexxam and codegen.
  - That code is **local to each `.so`**: librexbase has 495 toml++ symbols in its symbol table, and **0 in its dynamic table**. So the
    executable's `noex` copies can't interpose it, and it can't interpose theirs.
  - The two static SDK archives that link into the executable (`librexxenos.a`, `libtlsf.a`) have no toml++ at all.
  - On Windows the SDK DLLs only export what they mark, so the same holds there.
- This rests on the SDK keeping toml++ unexported. If the SDK ever became static, or exported toml++, the two modes would meet again.
  T1 below checks for that too.

## Does the static check cover every target, including future ones? No
`toml_config_test.sh` fails on main (3 targets) and catches a file defining 1, `(0)`, or `#undef`. But it reads only the two
CMakeLists files, and only `target_include_directories(<target> ... tomlplusplus)` written out in one call. Mutations it **misses**
(each one would build a TU with toml++ outside the check):

| # | Change | Result |
|-|-|-|
| T1 | a new target given the toml++ folder through a variable | missed |
| T3 | `include_directories(.../tomlplusplus)` for a whole directory | missed |
| T4 | a new `CMakeLists.txt` in a subdirectory (say `port/tools/`) | missed |
| T6 | the define only for one configuration (`$<$<CONFIG:Debug>:TOML_EXCEPTIONS=0>`) | missed |
| T5 | another toml++ config macro in one file (`#define TOML_ENABLE_FORMATTERS 0`) | missed |

**TC1. Medium (the guard): make the check look at what was built, not at how CMake is written.**
- toml++ 3.4 puts its mode in the symbol names. So the check that can't be bypassed is on the binary:
  - `nm -C eatlead` (and the launcher, and the tests) must show no `toml::v3::ex::` symbol.
  - More strictly: never both `ex::` and `noex::`.
- That catches T1, T3, T4 and T6, and a future SDK that exports or statically links its toml++. Run it in the headless suites, or as
  a post-build step.
- The cheap source-side complement:
  - a single `eatlead_toml.h` that `#error`s unless `TOML_EXCEPTIONS == 0` and then includes toml++
  - the test forbids including `toml.hpp` anywhere else, and forbids any `#define TOML_` outside that header (T5)

## Separate, and not fixed: the lavapipe teardown double free (my I1 from the integration review)
- With only lavapipe loaded (`VK_ICD_FILENAMES=.../lvp_icd.x86_64.json`), **20f3924 still aborts at exit, 3 of 3 runs, both boots:**
  - `double free or corruption (out)` or `(!prev)`, SIGABRT at teardown
  - the author's build does the same
  - **R aborts too, on a cold cache**, so it isn't the stored list
- That's the abort I recorded at 16bb9ff, where every toml++ user was already `noex` and the settings menu didn't exist yet. So it is a
  second bug, not this one: lavapipe-only, at exit, after the quit.
- The bisect to 4cdc16f and "fixes I1" are right for the `bad_alloc` abort on RADV and Windows. The branch name ("double-free") and
  notes/bugs.md shouldn't be read as closing the lavapipe double free.
- **TC2. Low (tests): `vulkan_exit_suite.sh` passes or fails by the machine's Vulkan device.**
  - On this server it picks the AMD GPU (RADV) unless told otherwise. On a machine with only lavapipe (CI, a container) it fails
    whatever the toml++ state.
  - **Fix:**
    - Print the device name in the results.
    - Either keep the lavapipe teardown abort as a known failure, with its own check, or fix it in the SDK. ASan on lavapipe is the next
      step.

## Verdict: fix/settings-exit-double-free at 20f3924 - **merge**
- It fixes the abort on main. main fails the suite 2/2 on RADV, and this branch passes 3/3.
- The game binary now has one toml++ mode, and the SDK's exceptions-on copy is sealed inside its `.so` files.
- **TC1:** before relying on `toml_config_test.sh` to protect future targets, replace or back it with the binary check. Today it
  misses five ways of adding a toml++ TU.
- The lavapipe double free is a separate open bug (TC2).

# Review: feature/settings-options-row at f607fc7 (2026-12-08)

**Scope:**
- the PC Settings row in the game's Options: the `PatchOptions` data patch, the strings, eatlead-quit-8 and its `-noquit` variant
- dialog_ops listeners returning bool (consume)
- `OnOptionsRow`, `Open()`'s nav reset, and `MenuPadFilter`'s drain after close
- settings_menu_suite O, P and N, and the updated `quit_outputs.sha256`
- the per-file `#define TOML_EXCEPTIONS 0`

**Method:**
- Read the diff.
- Trial-merged main `52b3ff1` + (1) + (2) in my scratch clone, and built it (-j4).
- Ran settings_menu_suite O P N A R, and the whole quit_suite.
- Two mutations of the B/A guards, each rebuilt and rerun.
- Checked the merged binary's toml++ symbols.
- Scratch only, all mutations restored (cmp against the branch file), no worktree touched, Dan's PC not touched.

## It doesn't compile on main as it stands
- (2) branches from before resume was merged. It makes dialog_ops listeners return `bool`, but main's `eatlead_resume.cpp` registers
  a `void OnDialogOp`, so the merge fails to build.
- **Fix:** rebase onto main and make resume's listener return `false` (it never consumes).
  - fix/resume-rl1-rl2 touches the same file (not that function), so whichever merges second needs the one-line change.
- With that one line patched in my scratch, everything below passes.

## Results on the merged build
- **settings_menu_suite:** O 6/6, P 5/5, N 5/5, A 10/10.
  - The row is served. A opens the panel from the main menu's and from the pause menu's Options. B closes it.
  - With `menu_items=false`, the quit rows are gone, the front end map is the disc's, and PC Settings is still there.
- **R** passed 2/2 on a quiet machine. It failed once while a second game was booting on the same machine:
  - The menu's config write stalled for 1.0-1.4 s, a single scripted RIGHT auto-repeated during the stall, and the restart came up
    in German, not French.
  - That's load, and the repeat logic predates this PR. Under a hitch a real player could see the same double step (SR3).
- **quit_suite:** all runs pass, 0 failures, including:
  - C: the Controller Layout show still reaches the glyphs
  - H: the 7 served files match the updated `quit_outputs.sha256`
- **Agrees with (1):**
  - The per-file `#define TOML_EXCEPTIONS 0` is the same token as (1)'s target define, so there's no redefinition.
  - (1)'s `toml_config_test.sh` passes on the merged tree.
  - The merged binary has no `toml::v3::ex::` symbols.
- **The data patch is carefully guarded:**
  - It checks the Options widget, group and size counts, the evaluation's bounds, the pause Options ShowDialog it copies, and that
    the clone's new op is exactly where it's put.
  - The new links and the bottom filler are edited only after their old bytes match.
  - The patch version is bumped, and `-noquit` has its own cache folder (N checks it isn't patching the map).
- **Byte-identity:** `quit_outputs.sha256` is regenerated from the C++ output. It pins the output against change, but it isn't an
  independent reference. The Expect checks are what make the patch safe.

## Findings
**SR1. Medium (tests): "the row's ShowDialog(DG_Options) is consumed" can't fail.**
- Mutation: `OnOptionsRow` opens the panel but returns `false` (not consumed).
- O still passes 6/6, with the same two `Show( DG_Options` lines in the log. The game's own op makes no logged show, so the count
  doesn't depend on the consume at all.
- Consuming is the PR's central change (the hooks skip `__imp__`), and nothing on the real game shows it happens.
- **Fix:** log in `Notify` when a listener consumes an op, and check that line, or check something the unconsumed op visibly does.

**SR2. Medium (tests): the B/A behaviour isn't checked.**
- Mutation: `g_draining = false` at close, so the B that closes the panel reaches the game.
- O and P still pass, with identical logs. Nothing logs or checks where the game is after the panel closes: still in Options, or
  backed out to the main or pause menu by that same B.
- The A side (`g_nav.Reset(g_last_buttons)`, so the A that opens the panel isn't taken inside it) has no test either.
- **Fix:**
  - Hold B for several polls in the script.
  - Log dialog hides, or the focused dialog, and check that Options is still up after the panel closes, and leaves only on the
    script's second B.
  - Add a held-A case for the open.

**SR3. Low: a frame stall while a direction is held repeats it.**
- Seen once under load (R above). The panel's repeat counts wall-clock hold time, so a 1 s hitch with RIGHT down steps twice.
- Cap the repeat to one step per polled frame, or reset the repeat timer after a long gap between polls.

## Verdict: feature/settings-options-row at f607fc7 - **merge after the rebase**
- The feature works on the real game from both menus, with and without the quit rows. The patch is well guarded, and it agrees
  with (1).
- Needed to merge: the rebase that makes resume's listener return `false` (it won't build on main without it).
- SR1 and SR2 should follow soon. Today the two behaviours that make the row safe (the op consumed, B not leaking) are untested,
  and both mutations pass the suite.

# Re-review: PR #23 feature/settings-options-row at 68d8e19 (on main b0ed440) (2026-12-08)

**Scope:**
- the rebase: resume's listener returns `false`, folded into d63afb0, and the per-file `TOML_EXCEPTIONS` define dropped
- SR1/SR2: held A to open and held B to close in O and P, then UP+A after the close
- the new `eatlead_dialog_ops: ... consumed` log line

**Method:**
- Built 68d8e19 in my scratch clone (-j4).
- Ran settings O, P and N, quit C and H, and resume V and Y.
- Four mutations of the guards, each rebuilt and run through O, then restored (`git checkout` in the scratch clone, tree clean
  afterwards).
- No worktree touched, Dan's PC not touched.

## The rebase
- Resume's `OnDialogOp` returns `false` on all three paths, with a "watches only" comment. glyphs and settings are the only other
  listeners, and both return bool.
- The per-file `#define TOML_EXCEPTIONS 0` in eatlead_settings_menu.cpp is gone, so it relies on (1)'s target define.
  - `toml_config_test.sh` passes.
  - The binary has 0 `toml::v3::ex::` symbols.
- Nothing else in the feature changed from f607fc7.

## The mutations go red
| Mutation | O |
|-|-|
| `OnOptionsRow` opens the panel but returns `false` (op not consumed) | **red** 2: no "consumed" line; UP+A opens no Controller Layout |
| the show hook logs "consumed" but still runs `__imp__` (the masking case) | **red** 1: UP+A opens no Controller Layout |
| no drain after close (`g_draining = false`): the held B reaches the game | **red** 1: UP+A opens no Controller Layout |
| no nav reset on open: the held A is taken inside the panel | **red** 1: "1 accepts" between opened and closed |

- **The log line can't mask a leak.** With the hook mutated to log and then run the op anyway, the "consumed" check still passes,
  as expected. But the focus check fails: the game re-shows Options, the focus leaves PC Settings, and UP+A no longer reaches
  Controller Layout. So the line is only an extra signal, and the game's own behaviour is checked separately.
- **The focus check isn't vacuous:**
  - The `Show( DG_ControllerLayout` line comes from eatlead_glyphs' own show-op log, which is on without kbm's debug flag (dropped
    from O and P).
  - It appears after the "after close" marker in the baseline, and is gone in all three mutations that should lose it.
- The "accept" check matches the panel's real `settings_menu: accept -> ...` line (the reset mutation produced one).

## Regression
- Baseline: settings O and P 16/16, N 0 failures.
- quit C and H 0 failures: the Controller Layout show still reaches the glyphs, and the 7 served files match.
- resume V and Y 0 failures on this build, so the bool listener and #25 work together.

## Findings
- **SR3** (the direction repeat under a stall) is documented as open in notes/settings-menu-impl.md. That's fine to merge with.
- Nothing new.

## Verdict: PR #23 at 68d8e19 - **merge**
- The rebase builds and runs on main.
- SR1 and SR2 are closed, with checks that each real mutation turns red, including a consume that is logged but not done.

# Review: PR #27 feature/settings-remaining-rows at dd9c66e (2026-12-09)

**Scope:** 25ded4a and dd9c66e on main 1eb2cd5:
- the new PC Settings rows: cursor timeout, vibration, both stick dead zones, controller in the background, resume on launch
- their strings in five languages
- settings suite W
- the rows audit in notes/settings-menu-impl.md

**Method:**
- For each row, traced where the SDK or port reads its setting (SDK at f0c1a4a, the pinned commit).
- Ran suite W on the worktree's Release build, which was current, from a scratch output dir.
- Ran a probe boot: Resume on launch toggled alone, then X.
- Mutated W twice in the worktree: rebuilt, ran W, restored with `git checkout --`, checked byte for byte, rebuilt again.
- The worktree is clean afterwards. Dan's PC not touched.

## Each row really changes what the game reads
| Row | Setting | Where it's read | Applies |
|-|-|-|-|
| Hide the mouse cursor | `ui.cursor_timeout` (f64, default 0) | `UISystem::UpdateCursorTimeout`, `RunFrame` on every frame; an `OnChange` watch resets the idle clock | now |
| Vibration | `hid.vibration` | `InputSystem::SetVibration`, on each call: off sends zero speeds | now, from the game's next rumble call |
| Stick dead zones | `hid.left/right_stick_deadzone` (0-0.99) | `ReadRawLocked` → `ApplyDeadzones` on every read | now |
| Controller in the background | `hid.sdl.background_events` | `Bind` → `SDL_SetHint(JOYSTICK_ALLOW_BACKGROUND_EVENTS)`, which SDL watches | now; registered only by the SDL driver, so hidden without it |
| Resume on launch | `eatlead.resume_on_launch` | `eatlead_resume.cpp:210`, at start-up | next start |

- **The dead zones don't touch keyboard-and-mouse aim.** `eatlead_kbm` adds its stick through the pad filter on the game's
  `XInputGetState` (`eatlead_pad.cpp`), after the SDK's dead zones. Small mouse movements aren't swallowed.
- **The background row works with the default drivers.** `hid.drivers` defaults to `sdl3` only. With an added `xinput` driver,
  XInput pads would still work in the background whatever the row says. That's an edge case for a hand-edited config.
- **The strings are fine.** Five languages for each row and help text, and the help text matches the settings' descriptions.

## Persistence: suite W 21/21 PASS
- The first boot changes each row and checks the file.
- The second boot loads that file, and each row steps from the stored value.
- Resume then logs "no save file, staying on the menu" instead of "off".

## Mutations: two of the author's four, both go red
- **Resume row removed:** W fails 4.
- **Right dead zone pointed at the left setting:** W fails 4.

## SW1. Medium: Resume on launch is counted in the restart banner, and X restarts for it
- **The claim:** the row is tagged "Next start" and kept out of the restart banner, because a restart now would resume at once.
- **What happens:**
  - `eatlead.resume_on_launch` is registered `rex::kRequiresRestart` (`eatlead_settings.h:51`).
  - So `GetMode` returns `kRestart`, `Set` writes the runtime layer, and the SDK sets `restart_pending` (`setting.cpp:621`).
  - `RegistryBackend::Pending` then returns true. `Menu::PendingCount` counts every row's pending setting, whatever its `Applies`.
  - `WithApplies(..., kNextStart)` only changes the tag text.
- **Proof:** a boot that toggled only this row, then pressed X, logged:
  - `accept -> eatlead.resume_on_launch=true`
  - `alt -> restart`
  - `restarting the app (1 pending change(s))`
- **What the player sees:**
  - The banner reads "1 change needs a restart" next to a row tagged "Next start".
  - X restarts at once from the front end. With a save, the restarted game resumes at once, which is the case the exclusion exists
    to prevent.
  - In a level it asks first, but the count is still wrong.
- **Why the tests miss it:**
  - The logic test's "never counted in the banner" case uses the updater's settings, which are normal-mode. The fake backend only
    marks non-normal settings pending.
  - W never looks at the banner or at X.
- **Fix (either):**
  - Have `PendingCount` skip settings whose row is `kNextStart`.
  - Or drop `kRequiresRestart` from `resume_on_launch`. It's read once at start-up anyway, so a runtime write is harmless.
- **Test:**
  - Add a logic test with a `kRestart`-mode setting on a `kNextStart` row: `PendingCount() == 0`, and `kAlt` is no effect.
  - Add a W step: X after the resume row, with no "restarting the app" in the log.

## SW2. Nit: turning vibration off doesn't stop a rumble already running
- `SetVibration` zeroes the speeds only on the game's next call.
- XInput motors keep running until then. SDL's stop on their own after `kRumbleDurationMs`.
- Most games refresh rumble every frame, so this is likely invisible. Sending a zero to each pad when the setting turns off would
  close it.

## Verdict: PR #27 at dd9c66e - **not yet** (SW1)
- The rows are right: each changes what the game reads, persists, and reloads, and W proves it with mutations that go red.
- But the one behaviour the review was asked to confirm, resume kept out of the restart banner, doesn't hold. It's a one-line fix
  plus two tests.

# Re-review: PR #27 feature/settings-remaining-rows at 4aae8f0 (2026-12-09)

**Scope:** b8e7887 and 4aae8f0, the fixes for SW1 and SW2:
- `Menu::PendingCount` skips rows tagged Next start
- vibration off posts zero motor speeds to the UI thread (`StopRumble`)
- the new logic test, and W's X-after-resume and motors-stopped checks

**Method:**
- Read the diff against the SDK's input system, the SDL driver and the UI thread code (f0c1a4a, unchanged).
- Mutated the logic test in a scratch export.
- Ran W on the worktree's clean Release build: **0 failures**.
- Ran a 300-press vibration stress boot.
- Ran a deadlock probe: a temporary 200 ms UI-thread stall posted ahead of `StopRumble`. The worktree was restored with
  `git checkout --`, checked byte for byte, and rebuilt.
- The worktree is clean afterwards. Dan's PC not touched.

## SW1: fixed, and no restart-needing row is dropped
- **The rows tagged Next start:** resume, and the four updater rows (check on startup, channel, interval, keep previous).
  - The updater settings are normal-mode, so they're never pending. The skip changes nothing for them.
  - **So resume is the only row whose behaviour the skip changes.**
  - The rollback button keeps `kFromMode`. `rollback_on_next_start` is restart-required, so it's still counted and still restarts,
    which is right.
- **The tag can't drift from the banner.** The tag text and the count both come from `GetApplies(row)`.
  - The remaining risk is a future row tagged Next start for a setting a restart would apply now. It would leave the banner silently.
  - Cheap guard (nit): a logic test asserting that every Next start row's setting is normal-mode, or on a short allow-list that
    holds only resume.
- **Mutation:** with the skip removed, the logic test fails 2 checks ("resume is not counted", "X does not restart"). Clean, it
  passes.
- **W:** "X after it: resume is not a restart change" and "X after it: no restart" pass in both boots.
- **Side effect, fine:** a restart taken for another pending change, such as fps, now resumes at once if resume was just turned on.
  That's the setting doing what it says, after a restart the player chose.

## SW3. High: StopRumble can deadlock the game (the SW2 fix)
- **The SDK's rule:** `input_system.cpp:624`, in `ReleaseUIBlock`, says code on the UI thread must never wait for the input
  system's lock (`state.mutex`). A reader holding that lock may be inside a driver call that waits for the UI thread.
- **`StopRumble` breaks it.** It posts `SetVibration` to the UI thread, and `SetVibration` takes the input system's lock.
- **The cycle:**
  1. The game's next `XInputGetState` takes the lock: `GetState` → `BeginReadLocked` → `RefreshDevicesLocked` →
     `SDL3InputDriver::GetDeviceRevision` → `Pump`.
  2. `Pump` calls `RunOnUIThread(SDL_PumpEvents)`, which is `RunSynchronous`, an unbounded wait.
  3. If the `StopRumble` task is ahead of that in the UI queue, the UI thread blocks on the lock. The guest blocks on the UI
     thread. Both hang for good.
  - This happens on every read whenever SDL events are up, with or without a pad.
- **Normally it wins the race.** The task is posted from the pad filter and usually runs before the next read. 300 headless presses,
  150 of them vibration-off, didn't hang.
  - But any UI-thread stall longer than a frame, at the moment vibration is turned off, closes the cycle. Examples: a slow frame, a
    present wait, a window event.
  - Earlier in this review I saw 1.0-1.4 s config-write stalls under load.
- **Proof:** with a temporary 200 ms sleep posted to the UI thread just before the `StopRumble` task (only that line changed):
  - The **first** vibration-off press hung the game: `accept -> hid.vibration=false` at 06:59:39.
  - No "motors stopped" line was ever logged.
  - "autoplay: the game did not read the pad for 10 s" repeated until the run was killed. It's a permanent hang, not a 200 ms one.
- **The premise of moving it to the UI thread doesn't hold.**
  - The pad filter runs in the `sub_82268C50` hook after `__imp__` returns (`eatlead_pad.cpp:88`). So the SDK's read has already
    released the lock.
  - Calling `SetVibration` right there, on the guest thread, is the same context as the game's own `XamInputSetState`.
  - It must not be called while holding the menu's `g_mutex`, though. The UI thread takes `g_mutex` to draw the panel, and
    `SetVibration` → `Pump` waits for the UI thread.
- **Fix:**
  - In `Set`, only raise an atomic flag.
  - In the pad filter, after `g_mutex` is released, exchange the flag and call `SetVibration(user, {})` for each user on the guest
    thread.
  - Or use a detached plain thread, like the capture pump. Never the UI thread.
  - Optionally `REX_ASSERT(!g_ui->IsUIThread())` before the call, so a later move back is caught.
- **Test:** W's "motors stopped" line can't see this. Keep the stress or stall probe as a manual check. The assert is the cheap
  permanent guard.

## Verdict: PR #27 at 4aae8f0 - **not yet** (SW3)
- SW1 is fixed and tested, and drops no restart row.
- But the SW2 fix brings in a deadlock that freezes the whole app, the review-round pattern again.
- Moving the call to the guest thread outside `g_mutex` is a few lines. Re-review after that.

# Review: PR #26 fix/toml-binary-check at c012f54 (2026-12-09)

**Scope:** d5c7f4a and c012f54, the fixes for TC1 and TC2:
- `eatlead_toml.h`, which `#error`s without `TOML_EXCEPTIONS=0`
- `toml_config_test.sh`'s source and CMake rules
- `toml_binary_check.sh`, and `EatleadTomlCheck.cmake` running it after every full Linux build
- `vulkan_exit_suite.sh`: the device name, and LP1 reported as KNOWN

**Method:**
- Mutated the worktree's existing Linux build (-j4) with my five TC1 cases plus two variants, then restored it with
  `git checkout --` and `rm`.
- Ran the full Release build after each mutation, and `toml_config_test.sh`.
- Ran `vulkan_exit_suite.sh` on RADV and on lavapipe.
- The worktree is clean afterwards, and its build is rebuilt and passing the check ("no work to do"). Dan's PC not touched.

## My TC1 cases: all go red
For T1, T3 and T4, the probe includes `toml.hpp` directly and uses toml++ with exceptions on. That's the way past the header's
`#error`.

| # | Change | Full build | `toml_config_test.sh` |
|-|-|-|-|
| T1 | a new executable given the toml++ folder through a variable | **FAIL**, binary check: t1probe has 7 `ex::` symbols | **FAIL**, direct include |
| T3 | `include_directories(...tomlplusplus)` and a new executable | **FAIL**, binary check (t3probe) | **FAIL** |
| T4 | a new `port/tools/CMakeLists.txt` with an executable | **FAIL**, binary check: `tools/Release/t4probe`, so the subdirectory walk finds it | **FAIL** |
| T6 | a library linked into eatlead, defining `TOML_EXCEPTIONS=0` for Debug only, through `eatlead_toml.h` | **FAIL**, the header's `#error` in Release | pass (the CMake rule allows `TOML_EXCEPTIONS=0` wherever it's written) |
| T6c | a file compiled into eatlead itself, with exceptions | **FAIL**, eatlead has 7 `ex::` and 19 `noex::` symbols, I1's exact shape | **FAIL** |
| T5 | `#define TOML_ENABLE_FORMATTERS 0` in one file | builds (it doesn't change the ABI namespace) | **FAIL** |

- **T6b, a static library with exceptions linked into eatlead, built clean.** That's harmless: nothing referenced it, so the linker
  never pulled the object in, and there's no second mode in the binary.

## Can the post-build check fail a legitimate build?
- **Stripped binaries:**
  - Nothing in the port strips at link: no `-s` and no install/strip in the presets, CMake files or scripts. The check reads the
    build tree before any packaging.
  - A stripped binary fails, with "no symbol table to check", by design and with a clear message. Fail-closed is right here.
- **Windows:**
  - It's skipped for anything but `CMAKE_SYSTEM_NAME` Linux, and that includes a cross build for Windows.
  - There the `#error` header and the source rules are the guard. That's stated in the cmake file and the README.
- **Today's build:** 2 binaries, one mode, in 1.7 s. The SDK's `.so` files export 0 toml++ symbols, so the ldd step passes.
- **Two edges to know, neither failing today:**
  - `--uses-toml` names eatlead, the disc tool and the launcher tests. If one of them stops using toml++, or LTO inlines every
    toml++ symbol away, the build fails with "uses toml++ but no noex symbol". The message names the cause.
  - **TC3 (nit):** the script runs `${NM:-nm}`, the binutils `nm`. The build uses clang 20, and CMake knows `CMAKE_NM` =
    `llvm-nm-20` but doesn't pass it. On a clang-only machine without binutils, every full build would fail with "no symbol
    table to check (nm: command not found)". Pass `NM=${CMAKE_NM}` in the custom command.
- **Fails open:** if `ldd` is missing, the exported-library part is skipped. That's minor; the symbol check is the main guard.

## Are the stated limits right? Yes
- **"Building one target alone skips it":** true. `ninja eatlead` doesn't run it, and nor does `--target eatlead-launcher-tests`,
  which is what reviews and the headless scripts use. Full preset builds run it, and that's what the README tells people to run.
- **T5-type macros can't be seen in the binary:** only `toml_config_test.sh` catches them, and it runs with the unit tests, not at
  build time. The test header lists it as its own guard, which is accurate.
- **The SDK's own exceptions-on toml++** is checked through what its libraries export, not through the subdirectory walk. That's
  the right boundary.

## TC2: vulkan_exit_suite on both devices
- **RADV:** prints `AMD Radeon Graphics (RADV GFX1103_R1)`, 0 failures.
- **lavapipe:** prints `llvmpipe (LLVM 15.0.7, 256 bits)`, 0 failures, 3 KNOWN (LP1).
  - R and W's real checks still pass and are still counted: the list written, 50 pipelines created, `warm.toml` written.
- **The KNOWN rule is narrow enough.** It needs all of: llvmpipe, exit 134, a glibc heap message, a stack frame in
  `librexgpu-xenos-vulkan.so`, and the crash after the logged quit.
  - I1's signs (`bad_alloc`, `out of memory`, `terminate`) rule it out. W checks for them before anything else.
  - `LIBC_FATAL_STDERR_=1` is right, since glibc writes heap errors to the tty otherwise.
- **Limit:** a new heap bug in the Vulkan teardown on lavapipe would also show as KNOWN. That's accepted while LP1 is open. The
  notes say so.

## Verdict: PR #26 at c012f54 - **merge**
- TC1 is closed. Every way I found of adding a second toml++ mode now fails the build, the config test, or both.
- The post-build check can't fail a legitimate Linux build today, and it skips Windows by design.
- TC2 is done: the device is printed, and LP1 is reported as known on lavapipe only.
- TC3, passing `CMAKE_NM`, can follow.

# Re-review: PR #27 feature/settings-remaining-rows at cd14419 (2026-12-09)

**Scope:** 30a0310, b638c99 and cd14419, the fix for SW3:
- `Set` only raises `g_stop_rumble`.
- `MenuPadFilter` calls `StopRumble` after the `g_mutex` block, on the game's thread.
- A Debug `REX_ASSERT` that `StopRumble` never runs on the UI thread.
- `eatlead_settings_menu.debug_ui_stall_ms`, a stall on the UI thread that holds `g_mutex`.
- Settings suite V.

**Method:**
- Read the fix against the SDK's input system, the SDL driver and the UI thread code.
- Ran V on the worktree's clean Release build.
- Ran three mutations in the worktree: rebuilt, ran the suite, restored with `git checkout --`, checked byte for byte, rebuilt.
- The worktree is clean afterwards ("no work to do"). Dan's PC not touched.

## The fix is right
- **`StopRumble` runs where the game's own rumble calls run.** The pad filter is called from the `XInputGetState` hook after
  `__imp__` returns, so the SDK's read has already released the input system's lock.
- **`g_mutex` is released by then.** The `HandleCommand` loop is now in its own block, so the UI thread can still take `g_mutex` to
  draw while `SetVibration` → `Pump` waits for it.
- **`exchange(false)` runs it once per raised flag,** for users 0-3, so multiple players are covered.

## Can the flag be lost or applied late?
- **Lost:** no. Only `StopRumble` clears it, after reading it.
- **Vibration back on before the filter runs:** the motors get one zero, and the game's next rumble call restores them. That's
  harmless.
- **No pad read while paused or alt-tabbed:**
  - The panel itself only works while the game polls user 0.
  - The game keeps polling in its pause menu, including the one opened on focus loss, and with background events off. The SDK
    then returns an idle pad, but the filter still runs.
  - So a change made on the pad is followed by a stop in the same poll. That includes A then B in one poll: the `g_open` branch
    was entered before B closed it.
- **SW4 (nit): a keyboard or mouse change can wait for the next open.**
  - Keyboard and mouse commands run on the UI thread and only raise the flag. `StopRumble` runs only inside the `g_open` branch.
  - So if the panel closes before user 0's next poll (Enter then Esc in one UI frame, say), the stop waits until the panel opens
    again.
  - Meanwhile the motors behave as before SW2: they stop at the game's next rumble call, which sends zero because vibration is
    off.
  - Moving `StopRumble()` above `if (!g_open.load() && !g_draining.load()) return;` closes it. It's a cheap no-op when the flag is
    down.

## The debug setting is harmless in Release
- It defaults to 0 and does nothing until set.
- It's `kDebugOnly`, which the SDK hides from its settings overlay outside debug builds.
- No row or string in the PC Settings panel references it (`_rows.cpp`, `eatlead_strings.cpp`).
- Set by hand, it only stalls the UI thread for its own milliseconds when vibration turns off.
- The assert compiles to nothing in Release, and has no side effects in Debug.

## Mutations: all go red
The author's first two didn't compile. Mine did.

| Mutation | Result |
|-|-|
| Clean | V 0 failures |
| M1: the stop posted to the UI thread (the 4aae8f0 code) | V **3 FAIL**: 0 stops, "did not read the pad" ×8, panel never closed (hung until killed) |
| M2: `StopRumble()` moved inside the `g_mutex` block | V **3 FAIL**, the same hang |
| M3: no `StopRumble()` call | V **1 FAIL** (0 stops); W **1 FAIL** ("vibration off stops a running rumble") |

- So V proves both deadlocks deterministically. The stall holds `g_mutex`, as drawing the panel would.

## Verdict: PR #27 at cd14419 - **merge**
- SW3 is fixed, on the right thread and outside both locks.
- V catches both ways back into the deadlock, and the no-stop case.
- The flag can't be lost. Its only lateness, SW4, is a keyboard edge that falls back to the old behaviour. It can follow.

# Review: PR #28 fix/toml-check-nm at 132d1cc (2026-12-09)

**Scope:** TC3 on main 48c7eb0:
- `EatleadTomlCheck.cmake` passes `NM=${CMAKE_NM}` through `cmake -E env`, or plain `nm` if CMake found none.
- `toml_binary_check.sh` fails clearly when it has no nm.
- The self-test checks that the script uses `NM`.

**Method:**
- Scratch export.
- Ran the self-test with GNU nm and with `NM=llvm-nm-20`.
- Mutated the script to ignore `NM`.
- Configured and built the standalone launcher (clang 20, -j4) with a PATH that has no `nm` at all.

## Findings
- **CMake passes its nm.** The generated rule runs `cmake -E env NM=/usr/bin/llvm-nm-20 bash .../toml_binary_check.sh`.
  - If CMake finds no nm, `CMAKE_NM` reads as `-NOTFOUND`, which is false, so the build falls back to plain `nm`.
- **A machine without binutils works.** With every `/usr/bin` tool except `nm` on PATH, the full launcher build passed: "2 binaries,
  one toml++ mode".
- **llvm-nm matches GNU nm where it matters.**
  - It prints the same "no symbols" for a stripped binary.
  - The demangled `toml::vN::ex::` and `noex::` names are the same.
  - The whole self-test (pure, mixed, stripped, none, a library that exports toml++) passes under both.
- **A missing nm is clear:** "no nm to read the symbols with ('…' not found; set NM to GNU nm or llvm-nm)", exit 1, before any
  binary is read.
- **The new self-test line goes red when it should.** With the script hard-wired to `nm=nm`, "should fail anything when NM names no
  program" FAILs. Clean, it passes.

## Verdict: PR #28 at 132d1cc - **merge**
- TC3 is closed. No new defects.

# Review: PR #29 fix/vibration-stop-kbm at d536d77 (2026-12-09)

**Scope:** SW4 (1fd01e6), plus a notes commit.
- `MenuPadFilter` calls `StopRumble()` before the early return for a closed panel. The call inside the open branch, after the `g_mutex` block, stays.
- New debug-only setting `eatlead_settings_menu.debug_ui_commands` ("seconds:cmd,cmd"). That long after the open, it posts the commands to the UI thread, which runs them together under `g_mutex`, the same way `KeyboardNav` does.
- Suite run K: the pad puts the cursor on Vibration, then `accept,back` runs on the UI thread. K checks that exactly one "motors stopped" line comes after "closed".

**SW3's rules still hold.**
- Both `StopRumble()` calls are on the game's pad-filter thread, after `__imp__` has released the SDK lock and outside `g_mutex`. The new call comes before the `g_mutex` block, and the old one after it.
- The `REX_ASSERT` (not the UI thread) is unchanged.
- `exchange(false)` means each raised flag gives exactly one stop, so the second call never doubles up. Clean V still gives exactly 2 "motors stopped" lines for 2 vibration-offs.
- The old in-branch call is still needed: a pad A raises the flag under `g_mutex` in the same poll, and that call stops the motors once the lock is released.
- The new call runs on every user-0 poll. Its cost is one atomic exchange.

**Run K covers the right case.** Log of the clean run:
- The UI thread (t…257) runs accept, then back, then "closed", all at 31.330–.331.
- The game thread (t…478) logs "motors stopped" at .346, with the panel closed.

**Debug setting is inert in Release.**
- It is `kDebugOnly`, so the SDK overlay hides it outside debug builds.
- The PC Settings panel builds its rows from an explicit list (`eatlead_settings_menu_rows.cpp`) with no `eatlead_settings_menu.*` or debug entries.
- The default is "", so `DebugUiCommands` returns at the missing-colon check. It is called only while the panel is open, and costs one string copy per poll.
- If set by hand in Release, it only replays panel commands the keyboard could send. The names are matched against `CommandName` over `kUp..kNextPage`, the whole enum, and unknown names are dropped.

**Builds and runs:** Linux Release, -j4.
- Clean: K 0 failures, V 0 failures.
- M1, the new call removed (exactly cd14419's placement): **K FAIL "the motors stop after the panel closed (0)"**, 1 failure. The test goes red on the bug it was written for.
- M2, the new call moved after the early return: K stays green. This is an equivalent mutant, not a gap. Every close (`Effect::kClosed`) sets `g_draining = true`, and the first closed poll goes through the draining path before it clears the flag. So a stop placed anywhere before the open/draining split catches it. The author's placement before the return is the simpler of the two and doesn't depend on that.
- Restored byte-identical (`cmp`), rebuilt ("no work to do"), `git status` clean at d536d77.

**Defects:** none.

**Verdict: merge.**

# Re-review: PR #29 fix/vibration-stop-kbm at 4c25c65 (2026-12-09)

**Scope:** d536d77..4c25c65, 4 commits.
- SR3: `PadNav::Update` counts at most `kMaxPollGap` (0.1 s) of any gap between reads as hold time, by pushing `next_repeat_` forward by the excess.
- V and K delete their config first.
- The suite's default output is now a folder of its own per invocation, and `check`/`between` ignore autoplay's echo of its own wait_for patterns.
- V waits on log lines instead of sleeps.
- `debug_ui_commands` now fires on a row label (`row.vibration:accept,back`) instead of a time after open.

**SR3 fix: correct.**

Logic test, with scratch copies (the worktree untouched):
- Clean: all passed.
- With the three SR3 lines removed: 3 FAIL ("a 1 s stall with it held does not repeat", "nor right after it", "the repeat comes after 0.4 s of polled hold").

My own probe, holding DOWN for 2 s at a fixed read period:

| read period | fix: downs | fix: first repeat | without fix: downs | without fix: first repeat |
|---|---|---|---|---|
| 1/60 s | 21 | 0.40 s | 21 | 0.40 s |
| 1/30 s | 18 | 0.40 s | 18 | 0.40 s |
| 0.10 s | 18 | 0.40 s | 18 | 0.40 s |
| 0.12 s | 13 | 0.60 s | 14 | 0.48 s |
| 0.15 s | 11 | 0.60 s | 12 | 0.45 s |
| 0.25 s | 6 | 1.0 s | 8 | 0.50 s |
| 0.5 s | 2 | 2.0 s | 5 | 0.50 s |

- Nothing changes at 30 fps or anywhere at or above 10 reads a second.
- Below 10 fps, the 0.4 s delay becomes 4 reads, then one step per read, as before. Under 10 fps the panel is barely usable anyway, and one step per read is the most it could do. This is an acceptable trade-off, not a defect. If it ever matters, raising `kMaxPollGap` to 0.25 s keeps 4–10 fps unchanged.
- **First read after a stall:**
  - A new direction gives one step and the full 0.4 s delay, because the press resets `next_repeat_` after the shift.
  - A release gives no step, and a press 1 frame later steps once.
  - The same direction held counts 0.1 s of the stall, so the hold effectively restarts.
  - A stall mid-repeat gives one step at the first read, then the normal 0.08 s cadence: the repeat resumes and nothing is skipped.
- **Reopening the panel after a long time:** `Reset` sets `next_repeat_` to infinity, and the gap shift keeps it infinite, so a direction held at open still waits for its release. The probe confirms it: 0 steps after a 5 s gap, then 1 step after release and press.
- `last_update_` isn't reset in `Reset`. That's harmless: the first read after reopening only shifts a `next_repeat_` that `Reset` or a fresh press overwrites anyway.

**debug_ui_commands (row-label form).**
- It takes `g_mutex` on the pad thread only after the setting is found non-empty with a colon. It sits outside the SDK lock, as the nav block already does.
- In Release it's empty and returns before the lock.

**Three passes of the full suite, back to back, in one folder** (`EATLEAD_TEST_OUT` fixed, Release, -j4 build): A I R L T C O P N W V K, **0 failures × 3**, 85 PASS each.

**SR4: not every run that writes a config starts clean.** Only the settings panel writes configs (`SaveConfig`), so only this suite matters. The other suites pass no `--app.config_file` and never change a setting.

| run | starts clean? | what the shared folder showed after each pass |
|---|---|---|
| A, R, W, V, K | yes, `rm -f` first | — |
| I | **no** | `always_skippable_cutscenes` alternates false → true → false |
| L | **no** | `fps` alternates 30 → 60 → 30 |
| C | **no** | ends at the default only because its last step (Y) restores it. A C run cut short leaves `eatlead_keys.rt=LMB,K` for the next run |
| T, O, P, N | write nothing | — |

The checks are value-agnostic today, so the passes stay green. But every second run starts I and L from a different config, which is exactly the class of flake this PR is about.
- **Fix:** add `rm -f "$out/I.toml"`, `rm -f "$out/L.toml"` and `rm -f "$out/C.toml"` at the top of those runs. Better: `run()` deletes `$out/$label.toml` itself, with a flag for W's second boot, which must keep the file.

**SR5 (nit):** the new default output folder (`settings-<date>-<pid>`) is never cleaned up. One full suite run leaves about 1.4 GB (the per-run caches) in `/tmp/eatlead-tests`, and every run now adds another. Delete the folder when there are no failures, or prune old folders.

**Worktree:** nothing mutated in it. Built at 4c25c65, `git status` clean.

**Verdict: fix first.** It's small: SR4 for runs I, L and C. The SR3 fix, V and K are right and can stay as they are.

# Re-review: PR #29 fix/vibration-stop-kbm at 335f46b (2026-12-09)

**Scope:** 4c25c65..335f46b, one commit.
- `PadNav::kMaxPollGap` goes from 0.10 to 0.25 s.
- The logic test gets a 5 fps case.
- Runs I, L and C delete their config first (SR4).

**Can 0.25 s let one stall, or an autoplay press, reach the 0.4 s repeat? No.**
- **One stall.** The press read sets `next_repeat_ = t + 0.4`. Each later read adds at most `min(gap, 0.25)`, and never more than the real time since the press, so one stalled read after a press counts at most 0.25 s.
  - Reaching 0.4 s needs either a stall plus ≥ 0.15 s of genuine hold, or two consecutive stalled reads of ≥ 0.2 s each. In both cases a person has really held the direction for 0.4 s or more of counted time, so a repeat is right.
- **An autoplay press** holds until both 0.15 s of wall time have passed and 2 pad reads have happened (`kPadPollsPerChange = 2`). `WaitPadPolls` checks every 2 ms.
  - Fast reads: release at 0.15 s, and at most 0.15 s counted.
  - Stalled reads: the press read counts 0, the next read counts ≤ 0.25 s, and autoplay releases within about 2 ms. A third held read would need the game to read again in those 2 ms, and would count only about 2 ms more.
  - The 10 s give-up path releases without a read, so the next read sees the release.
  - Worst case is 0.25 s plus a few ms, under 0.4 s. The author's argument in `settings-menu-impl.md` holds.
- **At 4–10 fps the delay is 0.4 s again.** The 5 fps case: press at 5.0, nothing at 5.21, repeat at 5.42.

**Mutations** (logic test built from scratch copies, the worktree untouched; clean: all passed):

| mutation | failures |
|---|---|
| adjustment removed | 2 FAIL (1 s stall repeats, "nor right after it") |
| cap 0.10 | 2 FAIL (incl. "5 fps: the repeat after 0.42 s") |
| cap 0.35 | 1 FAIL ("nor right after it") |
| cap 0.40 | 2 FAIL (1 s stall repeats) |
| gap check disabled | 2 FAIL |

The cap is pinned from both sides: below 0.21 the 5 fps case fails, and from 0.35 up the stall case fails.

**SR4 fixed.** I, L and C ran twice back to back in one shared folder (`EATLEAD_TEST_OUT` fixed, Release built at -j4): 0 failures both times.
- The config each run left is identical after both passes (I `always_skippable_cutscenes = false`, L `fps = 30`, C unchanged).
- Before the fix, those values alternated between passes.
- Every run that writes a config now deletes it first: A, I, R, L, C, W, V, K. T, O, P and N write nothing.

**Still open:** SR5 (nit), the per-run default output folder of about 1.4 GB is never cleaned up.

**Worktree:** clean at 335f46b. No mutation touched it.

**Verdict: merge.**
