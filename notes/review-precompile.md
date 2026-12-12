# Review: PR #12, feature/precompile-wizard at b70ae93 (2026-12-08)

**Scope:** `780b9a4`, `13095a2` and `b70ae93`:
- `core/shader_cache.*`: merging lists, rebuilding the `.xsh`, the lock
- `core/shader_state.*`, `core/shader_prep_job.*`
- the wizard's Preparing page
- the start-up dialog and its `Main` wiring
- `setup.iss`
- 30 new tests

**Spec:** `notes/precompile-interface.md` on feature/precompile-interface (196330e), including W1-W11 and the runtime side's answers and
changes.

**Method:**
- Read every changed line.
- Built the launcher tests from a scratch export (clang-20): **109/109 pass.**
- Ran 12 mutations, all restored. The export was deleted afterwards.
- Dan's PC not touched.

## What I checked and found sound

### The player can't be trapped
- **The wizard page:**
  - Quit is in the footer on the Preparing page, outside the disabled block.
  - Skip appears after 10 s (`kShaderPrepSkipAfter`).
  - Closing the window works throughout.
- **The start-up dialog** (`PrepareShadersAtStart`):
  - It runs its own `RunFrame` loop, which ends on window close, Quit (always shown), or Skip after 10 s.
  - Before 1 s nothing is drawn, but closing the window still works.
- **A failed or skipped run stamps nothing,** so the next start tries again. That's never a loop, because each start offers the same exits.
- **T1** (Skip never offered) is killed by `shader_page_offers_skip_so_a_stall_never_traps_the_player`.

### Player cache data is never deleted
- **A file in another format** (an older build, or the other backend) is set aside as `.old`, never removed. Only an *older* `.old` is
  replaced, as agreed in W11.
- **The player's records and shaders are kept:**
  - `.xsh`: the player's valid shaders go first, and recipes only add.
  - `.xpso`: the union, with the player's records first.
  - Records after a bad one are dropped. The SDK ignores those anyway.
- **A shipped list is refused** when it has a wrong version or records that don't verify. The player's file is then untouched.
- **Every write is to a temporary file, then a rename,** and the cancel flag is checked before each rename.
- **Mutations:**

| # | Mutation | Result |
|-|-|-|
| SetAside | deletes instead of renaming | KILLED (2 tests) |
| D3 | the rebuild drops the player's shaders | KILLED |
| C1 | merge commits after cancel | KILLED |
| C2 | rebuild commits after cancel | KILLED |
| C3 | the job stamps after cancel | KILLED |

### Stamp logic after updates
- `[prepared]` is current only when the exe version, `list_hash`, storage version and game manifest *all* match.
- An update changes `exe_version`, so `PrepareShadersAtStart` runs before the title, and only when the wizard didn't just run it.
- "Verify game files" goes through the wizard page.
- A missing or damaged state file counts as stale, which is the harmless direction.
- **S1, S2 and S3** (each input ignored in turn) are all killed.

### W5: the session lock
- `ShaderCacheLock` uses `LockFileEx` / `flock`, non-blocking. It's a local in `Main`, taken after the update check and before the wizard,
  so it is **held until `Main` returns, after the game has run.** The OS releases it on a crash.
- The descriptor or handle isn't inherited (`O_CLOEXEC`, and default security attributes on Windows), so a restarted copy can't keep it.
- A second instance that finds it held plans nothing: the planner returns `nullopt`, so no page and no start-up run.
- **K1** (the lock admits two holders) is killed.

### Others
- **W6:** paths come from `REX_PATHS().cache_root`, as agreed.
- **W9:** `setup.iss` always deletes `{localappdata}\EatLeadRecomp\cache`. In the SDK, only the shader storage lives under `cache_root`.
  The port also keeps `cache/eatlead_patch` there (quit menu data, see PR #4), so a reinstall must recreate it.

## Findings

**R1. High (integration): the stamp files don't match what the runtime reads.**
- The runtime side changed the contract at 03:26, three minutes after `780b9a4`. PR #12 never followed it:

| | Runtime side (feature/precompile-runtime) | PR #12 |
|-|-|-|
| `[prepared]` file | `<cache_root>/shaders/prepared.toml`, written only by preparation | `shaders/shaders.state`, alongside `[warm]` |
| `[warm]` file | `warm.toml`, written only by the runtime | `shaders.state` |
| `pipelines_usable` | one integer (`prepared["pipelines_usable"]`) | a table per render path |

- **As built, the runtime never finds the stamp.** `list_hash` reads as empty, and `pipelines_usable` as 0.
- So W7's rule degrades to "write `[warm]` whenever `total == 0`": exactly the misfire W7 fixed, now in the opposite direction.
- And `ColdReason` compares against an empty list hash.
- PR #12 also still carries its own `[warm]` model (`WarmStamp`, `ColdReasonFor`, `ShouldWriteWarm`, `SaveWarm`), which duplicates
  `precompile_model.*` on the runtime branch.
- **Fix:**
  - Write `[prepared]` to `prepared.toml`, with `version = 1` in its table.
  - Agree `pipelines_usable` with the runtime: either a scalar for the path in use, or a per-path table the runtime reads. The per-path
    table is more correct, so the runtime would change `precompile_model.cpp:85`.
  - Drop the `[warm]` half here.
  - Add a round-trip test that writes with this side's code and reads with the runtime's parser, once both are on one branch.

**R2. Low/Medium: after Skip, a detached job can still rename over the storage.**
- Skip sets `cancel` and moves on, and the game can start straight away. The job checks `cancel` *before* `WriteFileAtomic`, but nothing
  stops it once that check has passed.
- A Skip that lands during the final write lets the rename happen while the title is starting and the SDK may already have the file open.
  That's the very hazard W5 is about: on Linux the appends are lost, on Windows the rename fails.
- The window is small: Skip appears only after a 10 s stall, and the stall is usually a read, after which the job sees `cancel` before
  any rename.
- **Fix:** make cancel-and-commit atomic. Hold a small mutex from the cancel check through the rename, and have Skip take the same mutex
  to set `cancel`. Then no rename can follow a Skip.

**R3. Low: the backend comes from the platform, not the driver in use.**
- `ShaderPlanFor` picks D3D12 on Windows and Vulkan elsewhere.
- A Windows player on `gpu.driver=vulkan` gets a D3D12 `.xsh` written after every update. Their Vulkan `.xsh` is set aside as `.old`, and
  each later update replaces that `.old`, so the shaders they discovered in play are lost every second update. That costs pop-in, not
  saves.
- **Fix:** take the backend from the configured driver (or the SDK's `GetShaderStorageInfo()` once `73e5081` is pinned), and put it in
  the stamp.

**R4. Info:**
- **The constants** (`kFormats` versions and record sizes) should give way to `GetShaderStorageInfo()` once the pin includes `73e5081`
  (W3/W4). The table stays as the fallback.
- **A second instance** that doesn't get the lock still launches the game, and both SDKs append to the same storage. That's older than
  this PR, but the lock would be the natural place to warn.

## Verdict: PR #12 - **not yet: fix R1 first**
- The wizard side is sound on its own. It never traps the player, never deletes the player's cache data, stamps correctly after updates,
  and holds the W5 lock for the whole session. All 12 mutations are killed.
- **But the stamp contract with the runtime is broken (R1).** Merging both as they are gives a runtime that never sees preparation's stamp.
- R2 is worth fixing at the same time. R3 and R4 can follow.

---

# Review: the precompile runtime (2026-12-08)

**Scope:**
- **SDK** `eatlead/pipeline-precompile` at `202ead1`: 5 commits on eatlead/main.
  - `347fb9b` and `01b1ecd` were already reviewed (review-sdk.md, P1-P4). New here: `9a2e43c` (host GPU and storage versions), `73e5081`
    (record size) and `202ead1` (the storage kind from the tracker).
- **Port** PR `feature/precompile-runtime` at `a975549`:
  - `core/precompile_model.*`
  - `ui/precompile_screen.*`
  - the `Main` wiring
  - `precompile_hold_title=true` in the built-in defaults
  - the submodule pin moved to 202ead1

**Contract:** `notes/precompile-interface.md` at `fdc2f84`, items 1-9.

**Method:**
- Read every changed line on both sides, plus the SDK's input and UI block code (`input_system.cpp`, `ui_system.cpp`, `xam_ui.cpp`).
- Built the launcher tests from a scratch export: 91/91 pass.
- Ran 11 mutations of the model, all restored. The export was deleted afterwards.
- No game runs of my own: the author's RADV and Windows D3D12 tables cover the runtime, and D3D12 can't run here.
- Dan's PC not touched.

## The player can't be stuck behind the hold
- **The SDK side** (as reviewed before, unchanged): `WaitForTitleStart` ends on any of:
  - Done
  - `ReleaseTitleHold`
  - an unload (`launch_gate_ = {}` before teardown, with a stop callback that wakes the wait)
  - the timeout (600 s)

  The cases in the brief:
  - **A driver failure** counts a pipeline as failed and done, so the run still reaches Done.
  - **Zero pipelines** go straight to Done.
  - **A storage error** goes to Done through the scope guard.
- **The port side:**
  - **Skip** is always on the screen.
  - **The watcher** releases a hold stuck at `kNotStarted` after 5 s (`HoldLooksStuck`).
  - **The screen closes** on Done, or once the title is released, with a 2 s grace for the hold-start race.
  - **A cancelled run (Skip)** calls `ReleaseTitleHold`. The title starts, creation finishes in play, and `warm.toml` is written then.
- **Mutations** H1-H4 (stuck release late or never; the screen never closing on release or on Done) are all killed.
- **The remaining waits:**
  - A run stuck in `kTranslating` or `kCreating` (no known path) waits for Skip or the 600 s timeout.
  - SDK P3, "0 = hold forever", is still in 202ead1. Only a hand-edited setting reaches it, but clamp it.

## Stale or forged stamps can't hurt
- `warm.toml` and `prepared.toml` decide only **whether and when the screen shows, and its reason line.** The hold comes from the setting,
  and creation always runs.
- A forged warm stamp can at worst hide the screen for its first 0.5 s, then the "slow" rule shows it. A forged "cold" stamp shows it for
  about one frame.
- **Parsing is defensive:**
  - Reads are capped at 1 MB.
  - A damaged file, or one with an unknown `version`, gives no stamp, which counts as cold (the harmless direction).
  - A negative `pipelines_usable` is clamped to 0.
- **Mutations** V1 (version not checked), C1-C3 (driver version, MSAA, list hash ignored) and W1-W3 (warm written before Done, written when
  storage is unusable, never written for an empty list) are all killed.
- **The interface with PR #12 is still broken (R1 above):** this side reads `prepared.toml` and a scalar `pipelines_usable`, and the wizard
  writes `shaders.state`. With both merged as they are, `list_hash` is empty and usable is 0. That's harmless to the player: at worst one
  wrong reason line and a warm stamp written after an unusable storage. But W7 doesn't work until R1 is fixed.

## Cache versioning
- `warm.toml` carries `version = 1`, and anything else is refused.
- The SDK's getters report the storage versions and record size **of the selected driver**:
  - D3D12: `20261127`, 72-byte records, shaders `20201219`
  - Vulkan: 68-byte records
- `202ead1` moved the storage kind into the tracker as an atomic set at `kTranslating`. That fixes the data race in item 7, where the kind
  was read from the render-target cache on the GPU thread.
- The other getter fields are static versions plus provider data fixed at creation, so they're safe from any thread.
- Once both precompile PRs are in, PR #12 should take these getters and drop its constant table (W3/W4).

## Threads in the hold
- **The gate thread** is a `jthread` owned by `TitleState`, stopped before teardown, and resumes the guest main thread only after the wait.
  The UI and present threads keep running, so the screen draws.
- **The watcher** is a `jthread` in `PrecompileRuntime::State`. It's joined first in the destructor, before the dialog guards go, so it never
  outlives `reason`.
- **`precompile.reset()`** runs after `app.Run()` and before `app.Shutdown()`, so the graphics system is still alive.
- **The dialog** runs on the UI thread and uses only `GetPipelinePrecompileProgress` (lock-free) and `ReleaseTitleHold` (any thread).
- **The cold/warm decision** crosses threads through an atomic (`reason`).
- **One small race:** if the gate thread hasn't set `held` within 2 s, for example under heavy load, the watcher exits early ("the SDK
  opened no pipeline storage"). That loses the stuck-hold release and the warm stamp for that launch. Skip and the 600 s timeout still apply.
  Low; fix by returning only once `phase` has gone past `kNotStarted` or the hold is known to be off.

## The deadlock workaround, and what still triggers it
- **The root cause** is in the SDK. `InputSystem::GetState`, on a guest thread, holds the input mutex while it waits for the UI thread (in
  `GetDeviceRevision`). Meanwhile `ReleaseUIBlock`, run **on the UI thread** from `SyncOverlayBlock`, takes the same mutex.
- The screen no longer takes exclusive input, so it can't trigger it. That's right, since the title is held anyway.
- **Every other UI-thread `ReleaseUIBlock` while the title polls pads still can.** I traced them:

| Source | Deadlock risk? |
|-|-|
| Exclusive ImGui dialogs | the port has two, the wizard and the update dialog. Both run **before** `LaunchTitle`, so they're safe |
| The cutscene `SkipPrompt` and the glyphs layout panel | `DialogBase`, not exclusive, so safe |
| **The SDK's console overlay** (`WantsExclusiveInput() = true`) | **can deadlock**, opened and closed during play by its hotkey |
| **UI prompts** (`prompt_count > 0`) | **can deadlock**. A system message box during play counts as one (`xam_ui.cpp`'s `ScopedTitleInputBlock` itself runs on the guest thread and is safe, but the prompt's own block goes through `SyncOverlayBlock` on the UI thread) |
| Any future in-game exclusive dialog, such as the PC settings menu on `feature/settings-menu` | **must not be exclusive** until the SDK is fixed |

- **D1. Medium:** fix it in the SDK. Don't wait for the UI thread while holding the input mutex: release it around `RunOnUIThread`, or cache
  the device revision. Until then, at least the console overlay and in-play XAM prompts can freeze the game.

## The hold changes nothing when it's off
- **SDK:** with the hold off, `Launch` takes the `else` branch, which resumes the main thread exactly as before. No gate thread, and
  `WaitForTitleStart` returns at once.
- **Port:** `PrecompileRuntime` is still built. It adds one non-exclusive dialog that never draws (it closes after the 2 s grace), and a
  watcher that writes `warm.toml` at Done. Both are harmless.
- With `store_shaders=false`, or no cache root, it does nothing at all (`a93f66f`).
- **The one real difference when it's off** is SDK P1: stored pipelines are created in the background whatever the hold setting, so with
  the hold off a cold cache pops in. That's why this port turns the hold on by default, which is the P1 decision made. P2 (D3D12 never run)
  is closed by the author's six Windows runs.

## Findings
- **RT1. Medium, PLAUSIBLE: pad A probably can't press Skip.**
  - The screen checks `ImGuiKey_GamepadFaceDown`, but no code in the SDK's `src/ui` feeds the pad to ImGui (no gamepad keys, no
    `NavEnableGamepad`).
  - A pad-only player (a couch setup, or a Steam Deck in game mode) then can't skip. They wait for creation, which is about 110 ms with a
    warm driver cache, but unmeasured with a truly cold one, up to the 600 s timeout.
  - **Check:** one run with a pad and a debug-forced cold screen.
  - **Fix, if confirmed:** have the watcher poll the pad itself through the input system, from its own thread, never the UI thread (see D1).
- **D1. Medium (SDK):** the lock-order deadlock above. The port's workaround is right, but the bug remains for the console overlay and
  in-play prompts.
- **RT2. Low:** the watcher's early exit under a slow gate thread (see "Threads in the hold").
- **P3 (SDK, still open):** `precompile_hold_timeout_s = 0` holds forever. Clamp it, or treat 0 as the default.
- **R1 (PR #12):** the stamp files must match before both precompile PRs merge.

## Verdict
- **SDK `202ead1`: fine to pin.**
  - The three new commits are small, race-free getters.
  - The hold was reviewed before and is now proven on D3D12 by the author's runs.
  - D1 and P3 should follow as SDK fixes.
- **Port `feature/precompile-runtime` at a975549: merge after the RT1 check.**
  - No path traps the player: Skip, the stuck release, the SDK timeout, unload.
  - Stamps can't keep anyone held, versions are checked, the threads are sound, and off means off.
  - All 11 mutations of the model are killed.
  - The pad Skip needs one real check, and a fix if it's dead.
  - Merge R1's fix on the wizard side before or together with this.

---

# Re-review: PR #12, feature/precompile-wizard at 115ab15, together with feature/precompile-runtime a975549 (2026-12-08)

**Method:**
- Read `800551e` and the notes.
- Built the launcher tests from a scratch export of 115ab15: 112/112 pass.
- **Cross-branch check:** I added the runtime's own `core/precompile_model.{h,cpp}` from a975549 to that export's core library, plus one
  test of mine. It runs the wizard's real job, then reads its output with the runtime's real `LoadPreparedSummary`.
- Ran 7 mutations, all restored. The export was deleted afterwards.

## Does the runtime read what the wizard writes, field for field? **Yes.**

| | Wizard (115ab15) writes | Runtime (a975549) reads |
|-|-|-|
| file | `ShaderCachePaths::Prepared()` = `<cache_root>/shaders/prepared.toml` | `REX_PATHS().cache_root / "shaders" / "prepared.toml"` |
| table | `[prepared]`, `version = 1` | `["prepared"]` (version not checked, which is harmless) |
| `list_hash` | string, `ShippedListHash` | string, compared as an opaque value |
| `pipelines_usable` | integer: the maximum over **this backend's** paths | integer, clamped to at least 0 |
| `warm.toml` | never touched | the runtime's own |

- Both sides take the cache root from `REX_PATHS().cache_root` (W6).
- **My cross-branch test passes.** The runtime's reader sees `list_hash 18845c964b1ac3bf` = the wizard's = `ShippedListHash(shipped)`, and
  `pipelines_usable 2` = the wizard's.
- And with that value, the runtime's `ShouldWriteWarm(Done, total 0)` refuses to stamp warm. **So W7 works end to end.**
- **Info:** the repo's own check (`RuntimeLoadPreparedSummary` in `test_shaders.cpp`) is a copy of the runtime's reader. Once both PRs are
  on main, replace it with the real `LoadPreparedSummary`, as my test did, so a change on either side breaks a test.
- Using the maximum over paths is the safe side: when it's wrong, the runtime keeps showing its screen rather than stamping a cold cache
  warm.

## The fixes
**R1: closed.**
- Only `prepared.toml` is written, through `CommitFile`. The `[warm]` half and `shaders.state` are gone.
- Only this backend's lists count toward `pipelines_usable` (`list.format->api == api`).

**R2: closed.**
- `CancelToken::Commit` holds one mutex across the cancel check, the set-aside, the rename and the cleanup. `Cancel` takes the same mutex,
  so once it returns, nothing more is renamed.
- The slow part (writing the synced temporary file) is outside the lock. So Skip waits for at most one rename in flight, never for a
  stalled read.
- `shader_skip_never_races_the_last_rename` holds a commit open with the test hook.

**R3: closed.**
- The backend comes from the selected driver (`GetDriverName()`, and nothing with `store_shaders=false`), and it's in the stamp, so a
  driver switch triggers preparation.
- The other backend's `.xsh` is set aside under its own version (`.xsh.<version>.old`). This backend's own set-aside is merged back, then
  removed, in the same commit.
- `shader_rebuild_switching_drivers_back_and_forth_loses_nothing` covers the round trip.

**The space check moved off the UI thread: fine.**
- Install records a request, and `Tick` starts the copy once a fresh background check for that target is in.
- A change of target or choice clears the request, and the UI thread never waits.

## Mutation log (all restored)

| # | Mutation | Result |
|-|-|-|
| R2a | `Cancel` without the lock | KILLED (`shader_skip_never_races_the_last_rename`) |
| R2b | `Commit` ignores cancel | KILLED |
| R3a | the stamp ignores the backend | KILLED |
| R3b | this backend's set-aside never restored | KILLED |
| R3c | the other backend's file deleted, not set aside | KILLED |
| R1a | `pipelines_usable` left at 0 | KILLED (by mine and by `shader_job_prepares_and_stamps`) |
| R1b | the other backend's lists counted | KILLED |

## Findings
**R5. Low: there's one `.old` per version, so a skipped switch can still replace older shaders.**
- If the player switches driver and that start doesn't prepare (Skip, or another copy holding the lock), the SDK starts a fresh file. The
  next preparation then sets that file aside over the older `.old` of the same version.
- That costs only lazily rebuilt shaders, and the normal switch round trip (prepared each time) loses nothing.
- **Fix, if wanted:** merge into an existing `.old` instead of replacing it.

## Verdict: PR #12 at 115ab15 - **merge** (with feature/precompile-runtime, after the runtime's pad check, RT1)
- R1-R3 are closed, all 7 mutations are caught, and the two branches agree field for field in real code.
- Afterwards, switch the repo's cross-check onto the runtime's real reader.

---

# Review: SDK eatlead/input-lock-order at 01cc996 (D1) (2026-12-08)

**Scope:** one commit on 202ead1:
- `src/hid/input_system.cpp`
- the UI-wait hook in the test harness
- the reproducing test

**Method:**
- Read the diff, and every function in `input_system.cpp` that takes `state.mutex`.
- Checked `RunOnUIThread` and `RunSynchronous`.
- Built the SDK's `unit_tests` at 01cc996 in my scratch clone's submodule (-j4) and ran `[hid]`: **103 cases, 1249 assertions, all pass.**
- Two mutations, both restored.

## The fix
- `ReleaseUIBlock` no longer takes the input mutex. It sets `consume_held`, then lowers `ui_blocks`.
- Every read path (`GetState`, `TakePadPresses`, `GetCapabilities`, `SetVibration`, `GetKeystroke`, `GetPadInfo`) now starts with
  `BeginReadLocked`. That looks at `ui_blocks` once per read (`blocked`), and if no block remains it takes `consume_held` and marks every
  user's held buttons consumed, without recording any presses.
- **The ordering is right:** `consume_held` is stored before the decrement, and loaded after it with acquire/release. So a read that sees
  the block gone always sees the flag.
- **Nested blocks:** a release while another block remains leaves the flag set until the last one goes.
- `blocked` is per-read state, written and read only under the mutex, and no path reads it without `BeginReadLocked`.

## Lost or leaked buttons
- **Leaked:** none. A button held when the block ends is consumed by the next read until it is released, and the consume pass records no
  press edge, so `TakePadPresses` doesn't see it either.
  - **Mutation:** with the flag never set, three tests fail (`input_system_test.cpp:151` and `:330` among them).
- **Lost, Low:** the consumption now happens at the *next read*, not at the release.
  - A button pressed in the gap between the release and that read is swallowed until it's released.
  - That gap is one frame in play, but it can be long while nothing reads the pads, for example a held title or a load.
  - The old code had the same idea with a narrower window. Acceptable, but worth one sentence in the doc comment.
- **Behaviour change:** `ReleaseUIBlock` no longer refreshes devices or fires connection events. Those now come with the next read,
  which is harmless.

## Other lock paths
- **Who else takes `state.mutex`:** only `Start` and `Stop`.
  - `Start` runs at init.
  - `Stop` runs from `InputModule::Shutdown`, after the title has unloaded, so no guest reader is inside a driver call then.
- **UI-thread readers can't self-deadlock:** `RunOnUIThread` runs the function inline on the UI thread (`AppDriverContext`), and
  `RunSynchronous` returns false once the UI has stopped.
- **The XAM input block** is taken on a guest thread, so it was never part of this deadlock.

## The test reproduces it
- **What it does:**
  1. A guest-like thread reads a pad through a fake driver that waits for the UI thread.
  2. Meanwhile the console overlay closes.
  3. The read must finish.
  4. Then the held A must not reach the title, while a fresh press after its release must.
- **With `input_system.cpp` reverted to 01cc996^,** the test **fails in 3 s** (`g_ui_wait.timed_out`): the freeze, reproduced and caught.
  With the fix, it passes.

## Generic enough to upstream: yes
- Nothing in it is Eat Lead specific, and the change is confined to `InputSystem` and its tests.
- The commit message explains the lock order and the SDL3 `RunOnUIThread` pump that makes it real.
- Upstream should hear about the deferred-consume window and the deferred connection events (both above), so they can choose.

### Verdict: eatlead/input-lock-order at 01cc996 - **merge, and offer it upstream**
- It closes D1 at the root. With it, the console overlay and in-play prompts can no longer freeze the game, and the "never exclusive"
  workaround on the shaders screen becomes a choice rather than a requirement.

---

# Re-review: PR #14, feature/precompile-runtime at e225e7d (RT1) (2026-12-08)

**Method:**
- Read the diff.
- Built e225e7d (-j4) against the existing 202ead1 SDK install, used read-only.
- Launcher tests: 93/93 pass. Ran three mutations of the pad detector.
- **Shutdown runs:** Vulkan on lavapipe under Xvfb, with an empty cache so the hold is real, `eatlead_debug.precompile_screen_hold_ms`
  keeping the screen up, and SIGINT while it shows, 7 times. The build and logs were deleted afterwards.

## RT1: closed
- The watcher thread reads every pad through `IInputSystem::GetState` every 30 ms while the screen is visible and nothing has skipped.
- `PadSkipDetector` turns that into a Skip only for a **fresh** A while the screen shows:
  - an A held when the screen appears must be released first
  - one press skips once
  - hiding the screen disarms it
- **Mutations:** removing the arming, not disarming when the screen hides, and repeating while held are all killed
  (`precompile_pad_a_skips_only_when_freshly_pressed_on_the_screen`).
- **The A that skipped doesn't reach the title.** The watcher wraps `Skip` in `AcquireUIBlock` / `ReleaseUIBlock`, so the held A is
  consumed:
  - on 202ead1 when the block is released
  - on 01cc996 at the next read
- **No pad read on the UI thread.** `GetState` is called only from the watcher's `jthread`. The dialog itself only reads ImGui keys and
  calls `ReleaseTitleHold`.

## Shutdown
- `Main` now calls `RequestStop()`, then `app.Shutdown()`, then `precompile.reset()` (the join).
- **The worry:** after `app.Run()` returns, nothing runs the UI posts that the SDL driver waits on for every pad read
  (`Pump()` → `RunOnUIThread`). So a watcher `GetState` in flight at shutdown could block the join.
- **Measured:** SIGINT while the screen shows and the watcher polls, 7 runs (signal at 9 to 14 s): **every run exited 0 within 0-2 s.**
- **No hang observed.** I didn't pin down which step lets the in-flight read finish; the watcher's 30 ms sleep makes it rare that one is
  in flight at all.
- If it ever shows up, joining before `app.Shutdown()` (and skipping the read once a stop is requested) removes the question.

## Findings
**RT3. Medium: pin 01cc996 together with this.**
- On 202ead1 the watcher now holds the input mutex every 30 ms while the screen shows, and the SDL driver waits for the UI thread inside
  that read.
- An exclusive overlay or prompt that closes on the UI thread during the screen (the console overlay, say) is exactly D1's deadlock, now
  far more likely because something is reading pads.
- 01cc996 removes it. **Move the submodule pin to it in the same merge.**

**RT4. Info:**
- All four users' pads are ORed together, so any pad's A skips. That's fine for a loading screen.
- The debug `precompile_screen_hold_ms` is `kDebugOnly`, and 0 changes nothing (unit-tested).

### Verdict: PR #14 at e225e7d - **merge, with the SDK pin moved to 01cc996 (RT3)**
- Pad A now skips, without a pad read on the UI thread, and without the skipping A leaking into the title.
- Shutdown during the screen is clean in 7 of 7 runs.
- Merge it with PR #12 (the stamps agree field for field; see above).

---

# Integration review: integrate/sdk-pin-2 at 16bb9ff (2026-12-08)

**Scope:**
- the SDK pin to the fork's `eatlead/main` f0c1a4a
- the merges of PR #12 (7062625) and PR #14 (f08c08a), with their resolutions
- `ad291f3`: the SDK floor of 11, the FidelityFX notices, and one `prepared.toml` reader
- `16bb9ff`: the pin

**Method:**
- **SDK:** redid the three merges myself in my scratch clone's SDK submodule and compared trees.
- **Merges:** a combined diff of both merge commits, a line-level check of `notes/installer.md`, and every file the merges changed relative
  to both parents.
- **Version check:** configured against `sdk-shared` (0.13.1.1) and `sdk-shared-2` (0.13.1.11).
- **Tests:** launcher tests on a scratch export, **130/130 pass**.
- **Boots:** built 16bb9ff (-j4) against `sdk-shared-2`, read-only, and booted it on Vulkan (lavapipe, Xvfb), 16 times in all.
- Everything scratch was deleted afterwards, except a crash log of mine with no game data. No worktree touched, Dan's PC not touched.

## The SDK merge result vs the three reviewed heads: nothing extra
- **History:** f0c1a4a = 65a50da + merge 202ead1 (precompile) + merge 01cc996 (input lock) + merge e8cc62c (FSR/CAS). `git describe`:
  v0.13.1-11-gf0c1a4a.
- **Tree:** my clean merges of those three heads, in that order, onto 65a50da give tree `eecbe1e…`, which is **identical to
  f0c1a4a's.** So no resolution or extra change hides in the merge commits.
- **Info:** the fork's `eatlead/main` has since moved to 306e250 ("document ReleaseUIBlock", a comment only). The pin at f0c1a4a is
  fine. An SDK built from 306e250 reports 0.13.1.12, which still passes the floor.

## The port merge resolutions: correct
- **`port/launcher/CMakeLists.txt`:** both sides' sources (`shader_cache`, `shader_prep_job`, `shader_state`, `precompile_model`), both
  test files, the toml++ include, and both UI files. Nothing dropped.
- **`port/launcher/ui/launcher.cpp`:** both sides' includes and members. See "Startup order" below.
- **`notes/installer.md`:** for both merges and both parents, **no line from either parent is missing** from the result.
- **Other files the merges changed beyond both parents** are clean 3-way unions:
  - `test_review.cpp`: #11's W2 checks plus #12's R1 tests
  - `setup.iss`: #13's messages plus #12's `cache\` removal
  - `port/src/main.cpp`: against main's side, exactly the one `precompile_hold_title=true` default
- No conflict markers anywhere in `port`, `notes`, `release` or the README.

## Startup order in Main
1. Updates (a restart returns early).
2. `ShaderCacheLock` (W5).
3. The wizard (with its Preparing page) or `PrepareShadersAtStart`. Its dialog is removed when its scope ends, **before** `LaunchTitle`.
4. `LaunchTitle`.
5. `PrecompileRuntime` (the screen and the watcher).
6. `app.Run()`.
7. Then `RequestStop`, `Shutdown`, the join, and the lock released last.

So the two screens never overlap, preparation finishes or stops before the SDK opens the storage, and the lock is held for the session.
In dev mode there's no lock and no preparation, but the screen still runs, as intended.

## The version check
- `EATLEAD_SDK_MIN_PATCHES = 11`, with a comment listing what the 11 are.
- `sdk-shared-2` (0.13.1.11, `REXGLUE_VERSION_STRING` 0.13.1.11-dev.gf0c1a4a) is accepted.
- The old `sdk-shared` (0.13.1.1) is **refused** with the explanation.
- `sdk_version_check_test.sh` passes against the new floor (11 and 12 refused for a copy needing 13, and so on).

## The notices
- `THIRD_PARTY_NOTICES.txt` now has FidelityFX CAS (© 2020 AMD) and FSR 1 (© 2021 AMD), each with the full MIT text (identical to the
  SDK's `docs/licenses` copies). `THIRD_PARTY.md` lists them.
- `release.ps1` ships `THIRD_PARTY_NOTICES.txt` as is.
- **N1. Low:** the file is built by `release/make_notices.py`, whose `ENTRIES` has **no FidelityFX entries**. The two sections were added by
  hand, so rerunning the script drops them silently.
  - **Fix:** add the two entries (`sdk/docs/licenses/FidelityFX-CAS/LICENSE.txt` and `sdk/docs/licenses/FidelityFX-FSR/license.txt`) to
    `ENTRIES`, and regenerate.
  - The script also still labels the runtime "ReXGlue SDK v0.13.1".
- Nothing else new needs a notice: stb_truetype comes through ImGui and stb, and xxHash and toml++ are listed.

## New: a crash at exit on Vulkan when the hold creates stored pipelines (I1)
Boots of this build on Vulkan (lavapipe), quitting by autoplay 5 s after the front end:

| Launch | Runs | Result |
|-|-|-|
| cold (0 stored pipelines) | 1 | exit 0 |
| **warm, hold on** (9-31 pipelines created while held) | **9** | **all exit 134:** `double free or corruption (!prev)`, SIGABRT on the main thread during teardown, in `librexgpu-xenos-vulkan` → lavapipe `free` |
| warm, `precompile_hold_title=false` | 3 | exit 0 |
| warm, debug Skip after 1 ms (hold released before creation) | 2 | exit 0 |
| warm, `async_shader_compilation=false` | 2 | exit 134 |

- **The same abort happens with the 202ead1-only libraries** (the precompile branch without FSR/CAS or the input fix), in 3 of 3 runs. So
  it predates this integration: it comes from the pipeline-precompile branch's held creation on Vulkan.
- The author's Windows D3D12 runs (3618 pipelines held, exit 0) suggest it's Vulkan-only.
- **I missed it in the PR #14 review:** my shutdown runs all used a fresh cache, so nothing was ever created during the hold.
- **Impact:** every warm start on Linux/Vulkan crashes when the game is closed, writing a crash report. Anything saved at exit after the
  abort point is at risk. A Steam Deck (RADV) is the case that matters, and it's untested.
- **Next:**
  - Reproduce under ASan, or with `MALLOC_CHECK_=3`, on the SDK. The trigger is narrow: Vulkan, the title held, stored pipelines created
    during the hold, then a normal exit.
  - Until it's fixed, `precompile_hold_title` could default to on only for D3D12.
  - My crash log is in the session scratchpad (`int2-evidence/warm-crash.txt`).

## Verdict: integrate/sdk-pin-2 at 16bb9ff - **merge for Windows; not yet for a Linux/Vulkan build (I1)**
- The SDK pin is exactly the three reviewed heads, nothing extra.
- The merge resolutions are correct and complete, the startup order is right, and the version floor works both ways.
- The notices are present (N1 is a small follow-up), and the launcher tests are 130/130.
- **I1** is a reproducible abort at exit on Vulkan whenever the hold creates pipelines. It's older than this PR, but this PR is what pins
  it and turns the hold on by default.
  - Either fix it in the SDK before any Linux release, or make the hold default to on only for D3D12.
  - Then check a warm start on a Steam Deck or another RADV machine.

# Review: fix/shaders-quit-button at a1c3ab3 (2026-12-08)

**Scope:**
- **1d4ea6d:** `QuitPlacementFor(page)`, the Preparing shaders page's own Quit button, the footer link no longer shown on that page,
  and a test.
- **6415369:** notes only (the release dry run).
- **a1c3ab3:** `release.ps1` writes `notes.md` with `Write-Utf8NoBom`, and `Assert-NoBom` checks `notes.md` and `update.toml` after
  `make-update` and again under `-Publish`.

**Method:**
- Read every changed line, the rest of `DrawPreparingShaders`, `Frame` and `DrawFooter`, the picker wait, and ImGui 1.92.5's
  `ItemHoverable`. Read the whole of `release.ps1`'s notes path, from the CHANGELOG section to the upload.
- Built the launcher tests standalone from a scratch export (clang-20, -j4): **131/131 pass**.
- 4 mutations of `QuitPlacementFor`, all **killed**: shader page with no Quit, shader page back to the link, preflight losing its
  link, every page getting the link.
- Trial-merged onto current main `2925971` in my scratch clone: clean, 6 files.
- There's no PowerShell here, so `release.ps1` is reviewed by reading only; the author's three runs were on the PC. Dan's PC not
  touched, no worktree touched, scratch deleted.

## Quit can never be hidden or disabled: holds
- **On the shader page, Quit is drawn unconditionally:**
  - `DrawPreparingShaders` has no early return.
  - The page button sits after the optional Skip, outside any `if` except the placement check, and `Button` defaults to enabled.
  - The page is never `kFooterLink`, so it never offers two.
- **With a file picker open** ("Report a problem" works on this page too):
  - The page is drawn inside `BeginDisabled(picking)`, so the page button is disabled.
  - The footer then shows its Quit link, because `pick_wait_.QuitEnabled()` is always true.
  - The footer is outside the disabled block, and `SetInputBlocked` is cleared before it.
- So in every state exactly one live Quit is reachable. It sets the same `quit_` as the old link, so the shutdown path is the one
  the old link used.
- The panel auto-sizes, and the button sits above the footer where the old link was, so it's no more likely to be clipped on a small
  window than before.

## The BOM check can't block a legitimate release: holds
- **Where `notes.md` comes from:** the CHANGELOG section, read with `Get-Content -Encoding UTF8`, which strips a BOM at the start of the
  file. The section can't start on line 1 anyway, because line 1 is the title.
- **Where `update.toml` comes from:** everything except the notes is ASCII written by `make-update` (version, URL, hex hashes).
- **What can trip it:** EF BB BF anywhere means U+FEFF inside the CHANGELOG section's text. That's an invisible pasted character,
  which the updater would draw as an unknown glyph, so refusing it is right.
- **Paths:**
  - `$Out` is built from `$PSScriptRoot`, so the .NET `WriteAllText` can't resolve a relative path against a different current
    directory.
  - `Fail` exits the script from inside the function.
  - The loop's bound `i + 2 < Length` is correct, and the files are a few KB.
- **The `-Publish` re-check:** it only refuses files that really hold a BOM, for example ones left from a run of the old script.
  Regenerating them fixes that.
- One message nit: the stop names `notes.md` and says players would see it. The thing to edit is the version's section in
  `CHANGELOG.md`. Saying so would save a releaser a search.

## Findings
**SQ1. Low (cosmetic): two items with the ID "Quit" while a picker is open on the shader page.**
- The page button (disabled) and the footer link share the label, and so the ImGui ID, in the same child window.
- ImGui 1.92.5 counts ID conflicts in `ItemHoverable` *before* its disabled and hover checks. `ConfigDebugHighlightIdConflicts` is on
  by default, and nothing in the port or SDK turns it off.
- So hovering the footer Quit while a picker is open can draw a red box and ImGui's "conflicting ID" tooltip. Quit still works.
- The preflight page's blocking Quit with a picker open already had the same pattern.
- **Fix:** `Button("Quit##page")`, or set `io.ConfigDebugHighlightIdConflicts = false` in release builds.

**SQ2. Low (tests): the UI's use of the placement isn't tested.**
- The test pins `QuitPlacementFor`, and all four mutations of it fail the test.
- But removing or wrapping the `Button("Quit")` in `DrawPreparingShaders`, for example only after Skip appears, would pass everything.
  The UI isn't in the test target.
- Acceptable for a 4-line draw. A comment at the call site already points at the rule.

**SQ3. Info:**
- The CHANGELOG-pointing message (above).
- `WriteAllText` writes no trailing newline where `Set-Content` added one. `make-update` takes the text as-is, and the author's run
  shows the notes start correctly.

## Verdict: fix/shaders-quit-button at a1c3ab3 - **merge**
- The shader page always has exactly one live Quit: its own button, or the footer link while a picker is open. The placement rule's
  four mutations are all caught.
- The BOM check only fires on a real U+FEFF in the notes, which shouldn't ship. It can't trip on a CHANGELOG saved with a BOM, or on
  `update.toml`'s own fields.
- Launcher tests 131/131, and the branch merges cleanly onto main `2925971`.
- SQ1 (a `##page` suffix) and SQ2 are small.

# Review: feature/ship-shader-lists at 1a8c080 (2026-12-08)

**Scope:**
- the shipped pipeline lists (`release/shaders/*.xpso`) and `recipes.bin`
- `shader_lists.cpp`: `FindShaderRecipes`, `RebuildShader`, `ParseRecipes`, `AuditShippedShaders`
- `disc_tool audit-stage`, and the release.ps1 steps that run it and check the xpso versions
- release/shaders/README.md and the make_notices.py FidelityFX entries
- 1a8c080 on top of 9e41a9d: `$version` → `$listVersion`

**Method:**
- Read the diff and parsed the shipped `recipes.bin` with my own reader.
- Built the disc tool and the launcher tests from a scratch export (-j4).
- Ran `audit-stage --game` on the shipped files and on hand-made stages.
- Wrote a forged `recipes.bin` that carries one whole pixel shader's microcode, then audited it.
- Regenerated the notices.
- Scratch, and every `.xsh` it produced, deleted afterwards. No worktree touched, Dan's PC not touched.

## What ships is lists, offsets and deltas
- The shipped files are three `.xpso` lists (4594 RTV, 838 ROV and 77 Vulkan pipelines) and `recipes.bin`, nothing else.
  - The `.xpso` files hold hashes and render state.
  - `recipes.bin` ('ELSR' v1) is a path table, then 572 records. Each record is hash, type, source, delta count, dword count, path
    index, offset, then `(dword, xor)` pairs.
  - My reader ends exactly at the end of the file.
- 116 vertex shaders and 456 pixel shaders. Every pixel shader has 0 deltas. The vertex shaders have 1563 deltas in total, at most 20
  in one recipe, over 50712 microcode dwords.
- No `.xsh` ships. The audit refuses an `.xsh` anywhere in the stage, and requires `data/shaders` to be exactly the lists plus
  recipes, each re-serialized byte for byte.
- It fails closed:
  - `audit-stage` returns 1 if it can't open the game.
  - release.ps1 always runs `audit-stage $Stage --game game\disc`, with no switch to skip it.
  - The xpso version check compares against the SDK headers.
- Launcher tests 135/135. History is clean (no microcode in any commit). make_notices.py regenerates the committed notices
  byte for byte.
- **1a8c080 is right.** PowerShell variable names ignore case, so `$version` in the version loop overwrote the `-Version` parameter.
  - Every later use (the setup name, `make-update`, the URL, the signatures) would have carried the last list's version number.
  - The other case-only pairs in release.ps1 (`$Text`/`$text`, `$File`/`$file`, `$Exe`/`$exe`) are each local to their own
    function, so they're harmless.
  - Nothing tests release.ps1 (no pwsh here). The shaders worker's dry run is what caught this one.

## RS1. High (the guard): the audit can be bypassed through recipe deltas
- The writer limits deltas: only vertex shaders get them, at most dwords/2 (`shader_lists.cpp:155`). But `ParseRecipes` and the audit
  enforce none of that.
- A record may carry any number of deltas, on any shader type, for a hash no list uses.
  - The audit rebuilds it: disc bytes XOR deltas. The hash matches, so the recipe passes.
  - It then scans the staged files for 32-byte runs of rebuilt shaders. It doesn't find any, because the microcode is stored XORed
    against the disc, not verbatim.
- **Proof:** I took a 111-dword pixel shader from an `.xsh`, pointed its recipe at a run of zeros in a `.map`, and stored all 107
  non-zero dwords as deltas. Over zeros, each delta *is* the microcode dword.
  - `audit-stage --game` printed `OK (shader recipes rebuilt, no microcode)`, exit 0, the same as for the real file.
- So the audit doesn't enforce decision 9. It checks that the recipes rebuild, not that they hold only deltas. A bug in a future
  generator, or a hand edit, could ship a shader in plain sight.
- **Fix:** in `ParseRecipes`, or in the audit, refuse:
  - deltas on pixel shaders
  - more than about 32 deltas, or more than 25% of the shader's dwords (today's maximum is 20)
  - a recipe whose hash no shipped list uses
  - an offset run that is all zeros
  - Add the forged file as a test case. It must fail.

## RS2. Dan's decision: about a third of the shipped deltas are microcode verbatim
- Decision 9 says the XOR deltas "are meaningless without the player's file". That holds when the disc dword under the delta is
  non-zero.
- But **555 of the 1563 deltas lie over a zero dword on the disc**, so the delta equals the game's microcode dword there (the
  patched vertex-fetch fields).
  - These are 555 dwords out of 50712, scattered over 116 shaders. That is under 1.1%, and no 32-byte run.
  - They're fetch constants (stream, offset, stride, format) that the 360's D3D patches in at bind time. They aren't shader logic.
- My view: this is defensible, but decision 9 as written is false for these dwords, and Dan confirmed it on that premise. Either:
  - Dan re-confirms with the accurate statement ("deltas reveal the patched fetch fields, about 1% of vertex microcode"), or
  - the format stores those fields as data (stream, offset, stride, format), not as raw dwords. The installer re-encodes them.

## RS3. Low: shaders without a recipe aren't scanned
- The `--game` scan only looks for runs from shaders the recipes rebuild. Microcode of a shader with no recipe (one the generator
  couldn't place) could sit in a staged file, and the scan would miss it.
- The exact allow-list for `data/shaders`, and the `.xsh` refusal, make this hard today. The gap would open as soon as anything else
  game-derived is staged.
- **Fix:** also scan for the generator's input `.xsh` contents when it's at hand, or document the limit next to the audit.

## Verdict: feature/ship-shader-lists at 1a8c080 - **not yet**
- What ships today is clean. It's lists, offsets and small vertex-fetch deltas, with no `.xsh` and no microcode runs. 1a8c080 fixes a
  real release-breaking bug.
- But the audit is meant to make that a guarantee, and today it can be bypassed (RS1).
- RS2 needs Dan's explicit yes on the corrected statement before any release ships these recipes.
- Merge after RS1 (with the forged file as a failing test case) and RS2's decision. RS3 can follow.

# Re-review: PR #24 feature/ship-shader-lists at 21ab088 (2026-12-08)

**Scope:**
- the RS1 fix:
  - `RecipeDeltaProblem` in `ParseRecipes`: no pixel-shader deltas, at most 32, at most a quarter of the dwords
  - the audit: unused hashes; zero runs with `--game`
  - the generator using the same limits
- the synthetic forged-file test, and RS3's documentation

**Method:**
- Built the launcher tests and the disc tool from a scratch export (-j4).
- Ran `audit-stage --game` on the shipped `release/shaders` files, and on four forged `recipes.bin` variants made from them.
- Measured the shipped recipes against the limits.
- Scratch deleted, with every byte rebuilt from the disc. No worktree touched, Dan's PC not touched.

## What's right
- **Launcher tests 137/137.** The new tests cover each limit at its boundary (10 of 40 passes and 11 refuses; 32 passes and 33
  refuses; 0 pixel-shader deltas passes and 1 refuses), the forged file, a mostly-zero shader caught only by the zero-run check,
  and the unused-hash refusal. The forged shader is a synthetic pattern, not game data, which is right.
- **The shipped files still pass:** `audit-stage --game` says OK, exit 0. They're unchanged since 1a8c080.
- **My earlier forgeries are refused** on the real files:
  - a real vertex shader re-pointed at zeros ("37 deltas, more than 32")
  - a pixel shader with one delta ("deltas on a pixel shader")
- **A legitimate regenerated file can't be refused:**
  - The generator applies the same `RecipeDeltaProblem` to each candidate.
  - It keeps only recipes a shipped pipeline uses.
  - It drops pipelines whose shaders have no recipe, before the audit sees them.
  - A real recipe can't sit on an all-zero run (its first 4 dwords must match, and at most a quarter differ).
  - So a shader over the limit costs coverage, never a failed audit.
- The RS3 limit is documented clearly in `shader_lists.h` and the README.

## RS4. High (the guard): two ways round the new limits, both pass the audit on the real shipped files
The limits rest on "each delta is the true dword XOR the disc dword". Two things break that:

1. **Repeated indices.**
   - Nothing requires the delta indices to be distinct. `ApplyDeltas` XORs each pair in turn, so pairs on the same dword can carry
     arbitrary values as long as their XOR is the real patch.
   - **Proof:** I added 11 arbitrary dwords (plus one compensating dword) to a real 402-dword vertex shader's recipe, at index 0,
     staying within 32 deltas and a quarter.
   - Result: `audit-stage --game` printed OK, exit 0. The shader still rebuilds and hash-checks.
   - The values sit 8 bytes apart in `(index, value)` pairs, so the 32-byte scan can't see them.
2. **The type field is trusted.**
   - The "no deltas on a pixel shader" rule reads the recipe's own `type`. The audit never checks it against how the lists use the
     hash (`PixelShader()` or `VertexShader()`).
   - **Proof:** a pixel shader labelled type 0, with two cancelling deltas, passed the audit (OK, exit 0).

- **Together:** every recipe can carry up to min(32, dwords/4) dwords of anything. On the shipped file that's 964 dwords in
  vertex-shader recipes, plus 8479 in relabelled pixel-shader recipes: **about 37 KB**, enough for around a hundred whole shaders'
  microcode.
- It needs a deliberate forger or a badly broken generator, not today's generator. But the purpose of RS1 was that the audit
  *proves* decision 9, and it doesn't yet.
- **Fix** (both fit every file the generator writes: it emits ascending unique indices, non-zero values, and type from the
  storage):
  - `ParseRecipes`: delta indices strictly increasing (so unique, and `< dword_count` already holds), and no zero values.
  - The audit: a recipe's type must match its use. Type 0 for a hash in a `VertexShader()` slot, type 1 for `PixelShader()`.
    Refuse a hash used both ways.
  - Add both forgeries as synthetic tests, beside the existing one.
- With those in place the bound does hold: each delta can only be (true dword XOR disc dword), at most 32 of them, on vertex
  shaders, with at least 75% of each shader verbatim on the player's disc. That is RS2's level, which waits on Dan.

## RS5. Low: tight headroom, and a silent coverage cost when the limit drops a shader
- The shipped recipes reach 22.2% (20 deltas over 90 dwords), and 14 vertex shaders are already over 20%. The old generator
  allowed up to half.
- A regeneration after more play-testing can meet a vertex shader between 25% and 50%. It would now be dropped, with its pipelines.
- disc_tool counts such a shader under "not found" (`shaders_not_found`, documented as "nowhere in the game files"), so the cause
  is invisible.
- **Fix:** count the shaders dropped for exceeding the delta limits separately in `BuildShippedLists`, and print it in
  `make-lists`.

## Verdict: PR #24 at 21ab088 - **not yet**
- RS1 as reported is closed. The shipped files pass, and a legitimate regeneration can't be refused.
- But the audit can still be bypassed with repeated delta indices and a relabelled type (RS4): about 37 KB of arbitrary data passes
  on the real files.
- The fix is two small checks plus two tests. Re-review after that.
- RS5 can follow. RS2 waits on Dan.

# Re-review: PR #24 feature/ship-shader-lists at f235d83 (2026-12-09)

**Scope:** f235d83 on 21ab088, the RS4 and RS5 fixes:
- `RecipeDeltaProblem`: delta indices strictly increasing, no zero deltas
- the audit: recipe type against vertex or pixel use, refusing a hash used both ways
- `shaders_over_limit` in `FindShaderRecipes`, `BuildShippedLists` and `shader-lists`
- the two forgeries as synthetic tests, and the README and header notes

**Method:**
- Built the launcher tests and the disc tool from a scratch export (-j4).
- Ran `audit-stage --game` on the shipped files, and on six forged variants of the real `recipes.bin`.
- Regenerated the lists with `shader-lists` from the caches on this host, then audited the result.
- Mutated each new check, 8 mutations in all.
- Read the SDK's `PipelineCache::LoadShader` for the both-slots question.
- Scratch deleted afterwards. No worktree touched, Dan's PC not touched.

## What's right
- **Launcher tests 137/137.**
- **The shipped files still pass:** `audit-stage --game` OK, exit 0.
- **Every forgery is refused on the real files**, exit 1:

| Forgery | Refused with |
|---|---|
| 11 arbitrary dwords plus a cancel, stacked on dword 0 (my RS4 proof) | not strictly increasing |
| Two pairs on one dword, otherwise in order | not strictly increasing |
| A pixel shader relabelled type 0, no deltas | used as a pixel shader but its recipe says vertex |
| The same with two cancelling deltas | not strictly increasing |
| A vertex shader relabelled type 1 | used as a vertex shader but its recipe says pixel |
| A zero delta appended | a zero delta at dword 359 |

- **The generator matches the new parse rules.** `FindShaderRecipes` walks dwords in ascending order and emits a delta only when the
  disc and stored dwords differ. So its indices are strictly increasing and its values are non-zero by construction.
- **Can a real shader be used in both slots? No.**
  - The SDK hashes microcode only (`XXH3_64bits(host_address, ...)`), and `LoadShader` keeps one map for both types.
  - A hash seen as both a vertex and a pixel shader would get back the first `D3D12Shader`, with the wrong type. The vertex path then
    hits `REX_ASSERT(shader.GetType() == kVertex)`.
  - So a hash can't legitimately be used both ways. The `.xsh` records the type the emulator gave it, which is the slot it was loaded
    for.
  - The generator doesn't apply the type check itself. So a corrupt cache would fail the audit rather than be dropped. That fails
    closed, which is acceptable.
- **A regeneration on real inputs passes.** I ran `shader-lists` on this host's runtime `.xsh` plus the three shipped lists:
  - 47 recipes were written, with 0 not found and 0 over the delta limits.
  - `audit-stage --game` on the output: OK.
  - Only 47 of the 572 shaders are still in a local `.xsh`. The play-test caches aren't here, so this is a partial run, not the full
    one.
- **RS5 is done.**
  - `shaders_over_limit` is now separate from not-found, and only for hashes with no in-limit candidate.
  - `shader-lists` prints the count and each hash.
  - The header records the 22.2% and 20% headroom.
- **Mutations: all 8 go red.**

| Mutation | Tests failing |
|---|---|
| Increasing check removed | 3 |
| Equal indices allowed (`<` for `<=`) | 2 |
| Zero check removed | 1 |
| Both-slots branch removed | 1 |
| Vertex-type branch removed | 1 |
| Pixel-type branch removed | 2 |
| Over-limit counted as not found | 4 |
| Pixel uses merged into the vertex set | 11 |

## RS6. Nit: a parse refusal adds two misleading lines
- When `ParseRecipes` refuses the file, the audit also prints "data/shaders: no recipes.bin" and "5509 pipelines name a shader with no
  recipe".
- The first line is the real reason, and the exit code is right. The extra lines could send someone looking for a missing file.
- Skip the coverage check, and say "unreadable" rather than "no", when the file exists but doesn't parse.

## Residual (no action, under RS3)
- The slot check moves trust from the recipe's type field to the lists. A forger who also adds fake pipeline records could name a
  made-up hash.
- Each recipe still holds at most min(32, dwords/4) distinct, non-zero deltas over non-zero disc bytes. So every rebuilt blob is at
  least 75% verbatim on the player's disc.
- The audit can't tell a fake pipeline from a real one without the play-test `.xsh`. That is RS3's documented limit, and the bound
  is RS2's level, which waits on Dan.

## Verdict: PR #24 at f235d83 - **merge** (as code; shipping the recipes still waits on Dan's RS2 decision)
- RS4 is closed: both bypasses are refused in `ParseRecipes` and in the audit, on the real files and in tests.
- RS5 is done.
- The new rules fit everything the generator emits. The both-slots refusal can't fire on a legitimate shader, because the emulator
  itself can't hold one hash as two types.
- RS6 is a nit and can follow.
