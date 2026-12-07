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
