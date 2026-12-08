# Review: feature/sdk-submodule at 6bfc32e (PR #5), and SDK commit 65a50da (2026-12-07)

**Scope:**
- **The PR:**
  - `.gitmodules` and the `third_party/rexglue-sdk` pin
  - `scripts/build-sdk.sh` and `scripts/build-sdk.ps1`
  - the SDK lookup in `port/CMakeLists.txt`
  - the title-layer defaults in `port/src/main.cpp`
  - the README
- **The fork commit:** `65a50da`, "gpu/d3d12: apply decal polygon offset in the pixel shader on host
  RTs". Read in the fork checkout `matt-hazard-wt/sdk-depthbias`.
- **Method:**
  - Read every changed line, plus the SDK's settings registry (layers, `SetText`, `Save`, `Reset`).
  - Ran a fresh-clone test in this session's scratchpad (`fresh/`, `anon/`). The results are below.
  - No D3D12 here, so the shader side is reviewed by reading. Nothing on Dan's PC.

## Fresh clone

All of this ran in this session's scratchpad.

| Step | Result |
|-|-|
| `git clone --recurse-submodules` over https, **no SSH key** (like any member of the public) | **FAILS**: the submodule URL is SSH (`Permission denied (publickey)`). See D1 |
| `git clone --recurse-submodules` with Dan's SSH key | OK: `6bfc32e`, submodule at `65a50da` (`v0.13.1-1-g65a50da1`) |
| `JOBS=4 scripts/build-sdk.sh` | OK in **570 s**, installed to `third_party/rexglue-sdk/out/install/linux-amd64` |
| The script's registry cleanup | Removed its own entry only. The existing `tools/` entry was left alone (correct) |
| `cmake --preset linux-amd64`, no SDK arguments | OK: `Found ReXGlue SDK 0.13.1.1-dev.g65a50da1` at the submodule prefix |
| `cmake --build --preset linux-amd64-release -j2` (`game/` symlinked to the local disc) | OK in **340 s**: codegen plus 75 objects, and `Release/eatlead` links |
| Configure with a cached or explicit `rexglue_DIR` pointing at the old `tools/` SDK | Configures with **plain 0.13.1** and no error. See D2 |

- **RAM:** at -j4 for the SDK and -j2 for the port, it stayed within the ~8–10 GB free on this
  shared machine.
- **Cleanup:** the generated C++ and the binary stayed in the scratchpad and were deleted
  afterwards.

## The defaults' priority

- **Order of the layers:** `kDefault < kTitle < kFile < kEnvironment < kCommandLine < kRuntime`
  (`include/rex/setting.h:195`).
- **The built-in defaults lose to everything else.** `main.cpp` sets them with
  `SetText(kTitle, …)` in `OnConfigure`, before the config file loads.
  - `SettingsRegistry::SetText` ignores a write below the setting's current layer
    (`settings_registry.cpp:289`), and the file, environment and command line are all above
    `kTitle`.
  - **Verdict: the config file, environment and CLI still win.**
- **Saving leaves them out:** `Save` drops entries at `kDefault` and `kTitle`
  (`toml.cpp:233`), so a saved config never fixes the defaults in place.
- **Settings not registered yet** (`gpu.d3d12.*` on Linux) are parked in `waiting` and applied when
  they register (`settings_registry.cpp:283`).
  - That same rule makes a misspelt or missing setting silently do nothing (D2).
- **The values are valid:**
  - `anisotropic_override=5` is 16x (`graphics_system.h:48`, "1 to 5 for 1x to 16x").
  - `render_target_path` is `kInitOnly`, and `OnConfigure` is early enough to set it.
  - The other values are in range.

## SDK commit 65a50da (decal polygon offset in the pixel shader)

### Which draws qualify (`draw_state.cpp`, `GetHostDepthPolygonOffsetIfNeeded`, plus the call site in `command_processor.cpp`)

**Every one of these must hold:**
- a pixel shader that doesn't write depth
- the setting is on
- the host render target path (never ROV)
- a polygonal primitive
- `z_enable`, with a `zfunc` of `LEQUAL` or `GEQUAL`
- a non-zero normalised colour mask
- no stencil, and no alpha-to-mask
- a non-zero front or back polygon offset

**The choices are sound and conservative:**
- **Depth-writing shaders are excluded.** That is right: Xenos polygon offset applies to the
  interpolated z, not to shader-written depth.
- **`LESS`, `GREATER` and `EQUAL` decals keep the fixed-function bias,** with today's precision.
  That's a safe limit, not a defect.
- **Units:**
  - The slope term is multiplied by `kPolygonOffsetScaleSubpixelUnit`, then by
    `max(resolution_scale_x, resolution_scale_y)` when uploaded. Host-pixel derivatives shrink with
    resolution scale, so the scale grows to match the guest pixel. That matches the ROV path.
  - The constant term is used in depth units, halved for `D24FS8`, because host RTs store float24
    0…1 as float32 0…0.5. For `D24S8` it is used unchanged on unorm depth.
- **Front and back faces:** the shader chooses the front or back constants with the host
  front-face input. The host winding follows the guest's `front_ccw`, so they match.
- **Derivatives:** `ddx`/`ddy` of z are taken coarse at shader start, before guest flow control or
  kill (`dxbc_translator.cpp:478`), so they are defined.
- **The float24 conversion path:** depth is biased first, then converted. A biased depth can be
  larger than the raster depth, so these modes switch from `SV_DepthLessEqual` to `SV_Depth`.
  Correct.
- **Consistent pipelines:** `GetCurrentStateDescription` zeroes the fixed-function bias exactly when
  the pixel shader modification is one of the three new modes, so a stored pipeline can't apply
  the bias twice.

### Non-qualifying draws produce byte-identical shaders (by reading)

- **Translator:** every translator change is gated on `IsDSVApplyingPolygonOffset()`, which is
  false for modes 0–3 and under ROV.
  - `IsDSVWritingFloat24Depth()` only gains the two new float24 modes.
  - `IsDSVFloat24Truncating()` reduces to the old `== kFloat24Truncating` for the old modes.
- **Command processor:**
  - Moving `GetNormalizedColorMask` earlier is pure: it only reads registers.
  - The new system-constant block runs only when `host_depth_polygon_offset` is non-null.
  - Those `edram_poly_offset_*` constants are unused by non-ROV shaders in the old modes. So a
    stale value can, at worst, mark the constant buffer dirty. It can't change output.
- **The modification field:** it grows from 2 to 3 bits as the last field. Stored values 0–3 keep
  their meaning, so an existing `.xpso` still loads.
- **The author's harness** reports byte-identical DXBC for every cached shader at RTV 1x/2x and ROV.
  I did not re-run it, since it isn't in the commit. The reading above agrees with that result.

### MSAA

- In the new modes the shader writes **one depth per pixel** (`SV_Depth`, pixel-rate). On an MSAA
  host RT, that depth goes to every covered sample. The fixed-function bias it replaces was per
  sample.
- On a sloped surface, a sample half a pixel from the centre has a base depth that differs by
  about `0.5 * slope`. A decal that relies mostly on the constant offset can then lose that
  sample's depth test at triangle edges, which shows as edge speckle. ROV doesn't have this
  problem: it evaluates depth per sample.
- `notes/depthbias.md` (the "MSAA edge check" section) already names this as the one real risk. It
  proposes the right follow-up: sample-rate shading for the polygon-offset modes on MSAA targets,
  not skipping MSAA draws.
- **The check hasn't been done.** The A/B test only noted "no new decal regressions reported".
- **Upstream canary carries the same trade-off**, and it ships its version off by default. Ours
  defaults it on, both in the SDK and in the port, so a deliberate close-up check is owed before
  shipping (D4).

## Findings

**D1. Medium: the submodule URL is SSH, so a public clone fails.**
- **Where:** `.gitmodules`, `url = git@github.com:HandsomeStrife/rexglue-sdk.git`.
- **What happens:** both repositories are public. The README says
  `git clone --recurse-submodules`, but anyone without a GitHub SSH key gets this (shown in the
  fresh-clone log below):
  `Permission denied (publickey)… clone of 'git@github.com:HandsomeStrife/rexglue-sdk.git' into
  submodule path … failed`
  That covers playtesters building from source, contributors, and any future CI.
- **Fix:** `url = https://github.com/HandsomeStrife/rexglue-sdk.git`. Dan keeps pushing over SSH
  with `git config --global url."git@github.com:".pushInsteadOf https://github.com/`.

**D2. Medium: existing build folders silently keep the old, unpatched SDK.**
- **Where:** `port/CMakeLists.txt`. When `rexglue_DIR` is set, the existence check is skipped, and
  `find_package` uses `rexglue_DIR` first.
- **The cached value:** every existing build folder has `rexglue_DIR` cached. That includes the
  main checkout and the autoplay, flow, installer, quit and skips worktrees. It points at
  `tools/rexglue-sdk/out/install/linux-amd64`, which is **plain v0.13.1**
  (`v0.13.1-0-g0834472`, no `depth_bias_shader_offset`). Dan's Windows build folder will have the
  same kind of cached path.
- **What I ran:** configuring with that cached path:
  - `Found ReXGlue SDK 0.13.1 at (/srv/apps/matt-hazard/tools/rexglue-sdk/…)`
  - configure returns 0
  - the only sign is one STATUS line
- **The consequence:**
  - `main.cpp` still forces `render_target_path=rtv`.
  - On the old SDK, `gpu.xenos.depth_bias_shader_offset` doesn't exist. `SetText` parks it in
    `waiting` and returns OK (`settings_registry.cpp:283`).
  - So the build runs RTV **without** the fix, and the label flicker that ROV hid comes back. That
    is a regression against main's behaviour, with no error anywhere.
- **Fix, both parts:**
  1. In CMake, refuse a `rexglue_DIR` that isn't under `EATLEAD_REXGLUE_PREFIX`, unless it was
     passed on this configure run.
     - Simplest: always `unset(rexglue_DIR CACHE)` before `find_package`, and accept an explicit
       SDK only through `EATLEAD_REXGLUE_PREFIX`.
     - Also fail if the found version's describe string lacks the fork's commit (the installed
       package reports `0.13.1.1-dev.g65a50da1`).
  2. At runtime, check after configure that every name in `kTitleSettingDefaults` is registered.
     Log an error, or fail in a debug build, when one is still waiting. A misspelt or missing
     default would then show up instead of doing nothing.

**D3. Low/Medium: "Reset to default" ignores the shipping defaults, then the next start undoes the
reset.**
- **Where:** `SettingBase::Reset()` commits `kDefault` with the **SDK's** default
  (`setting.cpp:691`).
- **Scenario:**
  1. In the overlay, "reset" on `resolution_scale_x` sets it to 1, not the port's 2.
     `anisotropic_override` goes to 3 (8x).
  2. `Save` then drops `kDefault` entries.
  3. At the next start the title default (2x, 16x) applies again.
  - So a reset is temporary for live settings, and does nothing for restart-only ones
    (`resolution_scale_*`, `texture_cache_memory_limit_render_to_texture`).
  - The overlay also shows the shipping values as "changed from default".
- **Fix:** give the SDK a way for a title to change a setting's *default*, for example
  `SettingsRegistry::SetDefault(name, text)`, so that Reset, the overlay and Save all agree. Our
  fork can carry it. Until then, document that Reset means "the SDK's default for this session".

**D4. Medium (before shipping, not before merging): the MSAA edge check is still owed.**
- See "MSAA" above. In the polygon-offset modes, depth is pixel-rate on host MSAA targets.
- Our defaults turn the mode on, where upstream ships it off.
- Do the close-up decal-edge check on the PC at 1x and 2x, on a sloped labelled surface.
  - **If speckle shows:** force sample-rate shading for the three polygon-offset modes on MSAA
    render targets (`notes/depthbias.md` already describes this).

**D5. Low: scripts and pin hygiene.**
- **`build-sdk.sh`:**
  - It updates the submodule to the commit recorded by the superproject. Good: it never drifts to
    the branch tip.
  - It honours `JOBS`. Running it at `JOBS=4` here built the SDK in 570 s.
  - It removed only its own registry entry and left the existing `tools/` entry alone, which is
    correct.
- **`build-sdk.ps1`:** it hasn't been run on Windows (the commit says so). By reading:
  - `cmake --preset` is run inside the SDK folder, so its CMakeUserPresets are found.
  - `-j $Jobs` defaults to the core count, which on Dan's 12+ thread PC is fine for the SDK.
  - The registry removal compares case-insensitively with normalised slashes, which is right for
    `HKCU\Software\Kitware\CMake\Packages`.
- **`.gitmodules` has `branch = eatlead/main`.** That only affects `git submodule update --remote`.
  The pin is the recorded commit, `65a50da`, and it is pushed: `eatlead/main` and
  `eatlead/depth-bias-shader-offset` both resolve to it on GitHub.

**D6. Info: an older build that reads a newer pipeline cache.**
- `Modification::kVersion` was left unchanged, deliberately. A pre-fork exe reading `.xpso` entries
  in modes 4–6 sees them, masked to 2 bits, as modes 0–2, and builds pipelines it never uses.
- `notes/depthbias.md` accepts this ("wastes a little startup time"). It matters now that the
  updater has a rollback.
- Bumping `kVersion` on the next cache-format change would make old and new caches separate.

## Verdict

- **PR #5 (feature/sdk-submodule): merge after D1 and D2.**
  - D1 is a one-line URL change.
  - D2 is the dangerous one: without it every existing build folder silently ships RTV without the
    fix. Fix it in CMake (refuse a cached SDK outside the prefix), and add the runtime check that
    the defaults' settings exist.
  - D3 can follow as an SDK fork change.
  - The defaults themselves are correctly low-priority: the config file, environment and CLI win,
    and a saved config leaves them out.
- **SDK commit 65a50da: correct as written.**
  - The conditions that pick which draws qualify are conservative and correct.
  - The units match the ROV path, and the derivatives are taken before any guest flow control.
  - The fixed-function bias and the shader mode can't both apply.
  - Draws that don't qualify produce byte-identical shaders (by reading; this agrees with the
    author's harness result).
  - **Ship it only after the MSAA edge check (D4) on the PC.** It is the one behaviour the
    host-RT design can't match.

---

## Review: fork branch eatlead/pipeline-precompile at 01b1ecd (2026-12-07)

**Scope:** `347fb9b` (background creation of stored pipelines, progress, holding the title) and
`01b1ecd` (notes on the fixes already in it). The branch sits on top of the depth-bias commit.

**Method:**
- Read the D3D12 pipeline cache, the command processor, the tracker, the title gate and the
  settings, in `tools/rexglue-sdk` after `git fetch fork`. That checkout was not switched or
  changed.
- No D3D12 here, and the author states the D3D12 runtime is untested.

### What I checked and found sound

**Thread safety**
- **The queues:**
  - The normal and urgent queues are both behind `creation_request_lock_`.
  - A pipeline can sit in both queues, and `creation_claimed.exchange(true)` makes sure only the
    first pop creates it.
  - `urgent_queued` puts a pipeline into the urgent queue at most once.
- **The handoff:**
  - `FinishPipelineCreation` stores the state with release order, then sets `creation_finished`
    under `creation_finished_mutex_` before `notify_all`. So a waiter between its predicate check
    and its wait can't miss the wakeup.
  - The root signature that creation prepares is an atomic, and the draw re-reads it after the
    await (`GetRootSignatureByHandle`).
- **No lock-order risk:** `creation_request_lock_` and `creation_finished_mutex_` are never held at
  the same time.
- **`pipelines_`** is only changed on the command processor thread. Storage init and draws both run
  there, so a creation thread only ever touches stable `Pipeline*` objects.
- **Duplicate stored descriptions** are skipped before a `Pipeline*` is collected (the
  `equal_range` check), so no dangling pointer is queued.
- **The tracker:**
  - `Get()` is lock-free, so a progress callback can read progress, or call `ReleaseTitleHold`,
    without deadlocking.
  - Callbacks run in order under `notify_mutex_`.
  - Throttled updates (`Notify(false)`) return before taking it unless they win the 50 ms
    compare-and-swap. So at most one creation thread at a time is in a callback.
  - A guard reset from inside its own callback is handled. So is a guard that outlives the
    tracker, through a weak pointer.

**When a pipeline fails to compile**
- `CreateClaimedPipeline` finishes with `nullptr`, and the tracker counts it as failed **and**
  done. So the progress still reaches Done, and a held title still starts.
- Draws that use it are skipped, which is the same as before the branch.
- Every early return in `InitializeShaderStorage` before queuing calls `Finish()` through a scope
  guard, so a storage error can't leave the progress stuck at "translating".

**Can the hold deadlock or hang forever?**
- `WaitForTitleStart` returns on any of: Done, `ReleaseTitleHold`, an unload (`launch_gate_` is a
  `jthread`, and its stop callback wakes the wait), or the timeout. The timeout defaults to
  `precompile_hold_timeout_s = 600`.
- The stop callback is registered before the lock is taken, and `WakeWaiters` takes the mutex, so
  no wakeup can be lost.
- Storage init runs from the command processor's queued functions, which the worker loop runs
  without any guest commands. So holding the title can't starve the creation it waits for. The
  author's lavapipe run (held → 51/51 → started) shows this on Vulkan.
- With no shader storage, `storage_used` is false and nothing is held.
- **The one way to hang forever** is `precompile_hold_timeout_s = 0` ("never") together with a
  phase that never reaches Done. I found no code path that leaves it un-Done, but "0 = forever" on
  a hold is a footgun (P3).

**Can the non-held mode race the game's own pipeline creation?**
- Not by data race: the game's new pipelines go into the same priority queue, and the draw that
  needs one moves it to the urgent queue, which the creation threads serve first.
- **Waits are bounded:**
  - Colour draws share a budget of `async_pipeline_wait_ms` per frame (10 ms by default), then
    are skipped.
  - Depth-only draws, and synchronous compilation, wait until the pipeline exists. They create it
    on the processor thread if no creation thread has claimed it, so they wait for at most one
    pipeline compile, never for the whole queue.

### Findings

**P1. Medium: stored pipelines are now created in the background by default, so the first frames
skip draws.**
- `async_shader_compilation` defaults to **true**, so `create_in_background` is the normal path.
- **Before:** every stored pipeline was created before the first guest draw. A cold first run was
  a black wait, but the picture was complete.
- **Now, with the hold off (the default):** the title starts at once, and draws whose pipelines
  aren't ready are skipped after the 10 ms-per-frame budget. On a cold cache that means seconds of
  missing geometry in the first scenes.
- That swaps "black screen" for "pop-in", for every title on this SDK.
- **For Eat Lead:** turn `precompile_hold_title` on in the port's built-in defaults (title layer),
  with the planned loading screen fed by `OnPipelinePrecompileProgress`. Or else document that the
  first cold run pops in.

**P2. Medium (a pin blocker): the D3D12 path has never run.**
- D3D12 is the shipping driver. Untested so far:
  - the urgent queue
  - waiting until created for depth-only draws
  - the root-signature re-read after the await
  - the hold
- Before the port pins this branch, do a cold-cache run on Dan's PC (delete `cache/shaders/local`)
  with the hold on and off. Check the log for the "Creating N … in the background" line, the
  held/started lines, and `failed` = 0.

**P3. Low: `precompile_hold_timeout_s = 0` means "hold forever".**
- If anything ever leaves the phase short of Done (a future early return without the guard, or a
  driver failure after the hold was requested), the title never starts.
- **Fix:** make 0 mean "the default" or "no hold", or clamp the timeout to a maximum (say 15
  minutes) and log loudly when it fires.

**P4. Info:**
- **Callback timing:** subscriber callbacks run on creation threads under `notify_mutex_`, so they
  must be quick. Say so in the `OnPipelinePrecompileProgress` doc comment. A UI should copy the
  progress and return.
- **Failed pipelines:** they are counted, but only visible through the progress struct. Log
  "N pipelines failed" at Done, so a broken cache is visible in the log.
- **ABI:** `IGraphicsSystem` moved to version 5, which is an ABI change for any other title
  linking this fork.

### Verdict: eatlead/pipeline-precompile - **sound, but not ready to pin**

- The threading is careful and correct by reading. Failures can't wedge the progress, and the hold
  always ends in normal configurations.
- **Before the port pins this branch:**
  - P2: the first D3D12 runtime run, cold cache, hold on and off.
  - P1: choose on purpose between the hold and accepting pop-in. The default now pops in.
- P3 is a small hardening.

---

## Re-review: PR #5, feature/sdk-submodule at cfbf085 (2026-12-07)

**Scope:** `06ff15a` (the fixes for D1, D2 and D3) and the merge of main.

**Method:** run in this session's scratchpad (`fresh/`), using the SDK already built from the pin
`65a50da`, which is unchanged.

### Each finding

**D1: fixed.**
- `.gitmodules` uses `https://github.com/HandsomeStrife/rexglue-sdk.git`.
- An anonymous `git ls-remote` of that URL (SSH disabled) sees `eatlead/main` at `65a50da`.
- All 17 of the SDK's own nested submodule URLs are https too, so a public
  `--recurse-submodules` clone needs no key.
- The README shows maintainers `pushInsteadOf`.

**D2: fixed. I reproduced the case, and it now fails.**

| Step | Result |
|-|-|
| A folder configured with 6bfc32e's CMakeLists and `rexglue_DIR` set to the plain `tools/` SDK | rc=0, `Found ReXGlue SDK 0.13.1`: the old silent case |
| The **same folder** reconfigured at cfbf085, no arguments | **rc=1**: "This build folder is set to the ReXGlue SDK at …/tools/rexglue-sdk/… but this port uses …", with the remedy |
| `cmake -U rexglue_DIR` on that folder | rc=0, `0.13.1.1-dev.g65a50da1` from the submodule |
| A new folder with `-DEATLEAD_REXGLUE_PREFIX=<plain SDK>` | **rc=1**: "version 0.13.1, a plain release without our patches" |
| A new folder with `-Drexglue_DIR=<plain SDK>` | **rc=1** |

**The runtime check:**
- `FindUnregisteredTitleSettingDefaults` runs in `OnInit`, after the driver modules have
  registered their settings. It skips `gpu.d3d12.*` unless the driver is `d3d12`.
- `GetDriverName()` returns the setting, with `any` mapped to `d3d12` on Windows, so the skip is
  right.
- **Checked against the null GPU driver** that the headless tests use: I rebuilt cfbf085 and booted
  it headless with `--gpu.driver=null`. It ran normally, with **no** "built-in defaults name
  settings…" error, because the `rexgpu-xenos-null` module registers the `gpu.xenos.*` settings.
  So the check doesn't misfire in headless or CI runs.
- A Debug build fails init on a missing name, and a Release build logs it.

**D3: documented, not fixed.**
- The README and `main.cpp` now say "reset to default" goes to the SDK's default for the session,
  and the next start applies the built-in values again.
- That is what we agreed in the review. A real fix needs a `SetDefault` in the fork, or the
  planned PC Settings menu resetting to the built-in values itself.

### New findings

**D7. Low: the "patched SDK" version test expires at the next SDK release.**
- `rexglue_VERSION VERSION_LESS_EQUAL 0.13.1.0` rejects a plain 0.13.1 only.
- After the pin moves to a base of 0.14.0, a **plain** 0.14.0 (no patches, so the labels flicker
  again) passes it, because 0.14.0 > 0.13.1.0.
- **Fix:** test the patch count itself: `rexglue_VERSION_TWEAK` must be greater than 0, or the
  fourth version component greater than 0. Then the rule keeps working whatever the base version
  is.

**D8. Info:** `EATLEAD_REXGLUE_PREFIX` is cached as an absolute path. Moving or renaming the clone
gives "No ReXGlue SDK at …" until the cache is deleted. The message says what to do.

### Verdict: PR #5 at cfbf085 - **merge**

- D1 and D2 are closed, and D2's failure case was reproduced before and after the fix.
- The runtime check of the defaults works and doesn't misfire under the null driver.
- D3 is documented as agreed.
- D7 is a one-line hardening for the next SDK bump.
- The decal-fix MSAA check (D4) still stands before shipping.

# Review: feature/sdk-version-check at 9a28055 (D7) (2026-12-08)

**Scope:**
- `port/cmake/EatleadSdkVersion.cmake`, which holds the version rule
- the check's wiring in `port/CMakeLists.txt`
- `port/tests/sdk_version_check_test.sh`, plus its hook in `run_unit_tests.sh`
- the README text

**Method:**
- Read every line, and the SDK's `cmake/rex_version.cmake` to see what versions it actually reports.
- Ran the test on a scratch `git archive`, with CMake 3.31 (`tools/cmake-venv`) and with the system's 3.22.
- Ran 8 mutations. The scratch export was deleted afterwards.

## What I checked and found sound

### Parsing: right for every version the SDK can report
`rex_compute_version` emits four kinds of version. The rule handles each one:

| SDK build | Reported version | Result |
|-|-|-|
| exact tag | `0.13.1` | refused as the plain release |
| base plus N commits | `0.13.1.N-dev.gSHA` (the package file holds `0.13.1.N`) | accepted when N >= the minimum. The suffix is tolerated, because the regex isn't anchored at the end |
| floor ahead of the tag | `0.14.0-dev.gSHA` | refused, other base |
| no git | `0.13.0.0-dev.unknown` | refused, other base, and the message names this case |

- A 4th part of `0` makes `if (CMAKE_MATCH_3)` false. That still gives 0 patches, which is correct.
- `0.13.10` doesn't count as base 0.13.1, because the base is compared as a whole string.
- Dan's Windows cherry-pick (`v0.13.1-2-ga3dd47c`) gives 0.13.1.2, which is accepted.

### Error messages and override
- **The error is plain English.** It names the prefix, the version it found, what the port needs and why it was refused (plain release, other
  base, too few patches, or unreadable), what breaks without the patches, how to fix it, and the override.
- **The override:** `-DEATLEAD_ALLOW_UNPATCHED_SDK=ON` turns the error into a warning that carries the same text, and the configure
  continues.
- **Dropping the version from `find_package`** is fine. The version file still loads and sets `rexglue_VERSION`, and the check explains a
  wrong version better than `find_package` did.

### The test
- All 16 cases pass with CMake 3.31: 13 against the real rule, plus 3 against a copy that needs 2 more patches, which proves the count is
  actually compared.
- **Mutations:**

| # | Mutation | Result |
|-|-|-|
| M1 | base not compared | KILLED |
| M2 | `>=` becomes `>` | KILLED |
| M3 | any patch count above 0 accepted | KILLED |
| M4 | override ignored | KILLED |
| M5 | check skipped | KILLED |
| M6 | regex anchored at the end, so a suffix breaks parsing | KILLED |
| M7 | 4th part ignored | KILLED |
| M8 | override message logged as STATUS instead of WARNING | **survived** |

## Findings

**K1. Low/Medium: the unit suite now fails by default on any machine with CMake older than 3.25.**
- That includes this server, whose `cmake` on PATH is 3.22.1.
- The script prints "FAIL: cmake version 3.22.1, need 3.25+" and exits 1. `run_unit_tests.sh` counts that as a failing test, so the
  header-only suite, which needs no SDK and no game data, goes red without a single test failing.
- That is a guard firing on legitimate work: everyone either sets `CMAKE=` every time or learns to ignore a red suite.
- **Fix:** without a suitable CMake, print `SKIP` and exit 0. Or, better, fall back to `<repo>/tools/cmake-venv/bin/cmake` when it exists,
  and skip only if neither is found.

**K2. Low: a patch count is not proof of which patches are in.**
- The count says "N commits after the tag", not which commits they are. A side branch with the same number of commits passes the check.
- **A real case in this repo:** the presenter branch built alone (`v0.13.1-1-ge8cc62c`) reports 0.13.1.1. It would be accepted although it
  lacks the depth-bias fix this check exists to protect. (Its worktree install reports `0.13.1` only because it was configured before the
  commit: the SDK fixes its version when CMake configures, not when it builds.)
- This is the D7 design, and it closes D7's actual gap (any patch count was accepted), so it's not a blocker.
- **If you want it exact:** `rexglueConfig.cmake` also sets `REXGLUE_VERSION_STRING` (`0.13.1.1-dev.g65a50da1`), which includes the SHA.
  When the submodule is present, the port could check that the pinned commit is an ancestor of that SHA, with
  `git -C third_party/rexglue-sdk merge-base --is-ancestor <pin> <sha>`, and fall back to the count rule otherwise.

**K3. Info:**
- **M8 survives:** the test classifies by text, not by severity. Grep for "CMake Warning" in the `warn` case.
- **Test folder names:** they come out as `..-<version>`, because the folder name is taken from `$port`, which is `tests/..`. They are
  hidden from `ls` but harmless. `basename "$(cd "$src" && pwd)"` fixes it.
- **The README** tells whoever moves the pin to update both values. A one-line check in `scripts/build-sdk.*`, comparing
  `git describe --tags` of the pin with the two values, would catch someone forgetting.

## Verdict: **merge after K1**
- The rule is right for every kind of version the SDK can report, and the message is clear.
- The override works, and 7 of 8 mutations are killed.
- **K1** needs to be fixed so the unit suite doesn't go red on machines with an older CMake.
- K2 and K3 can follow.

## Re-review: PR #9, feature/sdk-version-check at 614d95e (2026-12-08)

**Scope:** `614d95e`, the test script only. It covers K1 (SKIP, with a fallback to `tools/cmake-venv`) and K3 (a severity check for M8, and
the folder names). The rule and the CMake wiring haven't changed since 9a28055.

**Method:**
- Read the diff.
- Ran the script on a scratch export (with `tools/cmake-venv` linked in) under six CMake setups, and redid M8.
- The export was deleted afterwards.

### K1: closed. The SKIP cannot hide a real failure

| Setup | Result |
|-|-|
| default (venv present) | all 16 cases pass |
| `EATLEAD_TEST_NO_VENV=1`, PATH cmake 3.22 | `SKIP ... (tried: cmake)`, exit 0 |
| `CMAKE=/usr/bin/cmake` (3.22), venv present | the venv is used, all pass |
| `CMAKE=/nonexistent` | 16 FAIL ("no result"), exit 16 |
| `CMAKE=/nonexistent` with `NO_VENV` | 16 FAIL, exit 16 |
| no cmake on PATH, `NO_VENV` | FAIL, not SKIP (see S1) |

- **The SKIP only fires when every candidate runs and reports a version below 3.25.** A working 3.25+ CMake is always picked, including 4.x
  (`v[1] > 3`).
- So the SKIP only stands for "no usable tool", never for a failing case. On this machine, where the venv exists, a SKIP can't happen.

### K3: closed
- **M8 (STATUS instead of WARNING) is now caught:** both override cases go red.
- An `AUTHOR_WARNING` still counts as a warning. That's acceptable, since it is still a warning.
- Only the two override runs have a "CMake Warning" in their log, so no unrelated warning can satisfy the check.
- The folders are now named `port-<version>`, not `..-<version>`.

### Findings

**S1. Low: a missing binary counts as "3.25+".**
- `cmake_ok` pipes `--version` into awk without `pipefail`. With no output, awk never reaches its `NR == 1` block and exits 0.
- So a nonexistent `$CMAKE`, or no `cmake` on PATH at all, is chosen as usable. The script then reports 16 "no result" FAILs instead of a
  clear message: a SKIP in the no-cmake case, or "CMAKE=... not found".
- This errs the safe way (loud, never a false pass), but the cause is hidden.
- **Fix:** add `END { exit NR == 0 }` to the awk script, or check `command -v "$1"` first. If `$CMAKE` was set explicitly and is missing or
  too old, FAIL naming it instead of silently trying the next candidate.

**S2. Info:**
- An explicit `CMAKE=` that's too old is silently replaced by the venv. The run is still valid, but the user's choice isn't respected or
  mentioned. Echoing which CMake was used would make it visible.

### Verdict: PR #9 at 614d95e - **merge**
- K1 and K3 are closed.
- The SKIP can't mask a failing case.
- S1 and S2 are cosmetic and can follow.
