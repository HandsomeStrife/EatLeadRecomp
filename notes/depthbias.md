# Decal depth bias on the RTV path: SDK backport and Windows A/B test (2026-12-07)

This fixes the TOFU-label flicker (graphics.md, Job 1) on the fast host render target path (RTV), so the port can drop ROV.
ROV fixes the flicker, but it costs GPU time and its pipelines take ~1.9 s each to compile cold (shaders.md).

## What was done
- **SDK branch** `eatlead/depth-bias-shader-offset`, commit `3b14071`, on top of v0.13.1.
  - Worktree: `/srv/apps/matt-hazard-wt/sdk-depthbias`. `tools/rexglue-sdk` (the shared SDK every worker builds against) is untouched.
  - Patch file: `/srv/apps/matt-hazard-wt/0001-gpu-d3d12-apply-decal-polygon-offset-in-the-pixel-sh.patch`.
  - SHA-256 of the 10 changed files: `/srv/apps/matt-hazard-wt/depthbias-files.sha256`.
  - Not pushed, and no upstream PR. The fork/submodule question is with Dan.
- **What it is:** the `depth_bias_shader_offset` part of xenia-canary PR #1131. The other backports in that PR are not included.
- **Which draws it covers:** polygonal draws with depth test LEQUAL/GEQUAL, colour writes, no stencil, no alpha-to-mask and a non-zero
  guest polygon offset. For those, the pixel shader writes
  `SV_Depth = z + max(|ddx z|, |ddy z|) · scale + offset` (front or back face), and the pipeline's fixed-function `DepthBias` is zeroed.
  Shaders that write their own depth are excluded, and ROV ignores it.
- **New setting:** `gpu.xenos.depth_bias_shader_offset`, **default on**. Upstream defaults it off. Restart required.
- **Cache compatibility:** existing `.xpso` caches and the installer's shipped lists stay valid. The pixel `depth_stencil_mode` field grew from 2 to 3 bits;
  it's the last field, so `kVersion` is unchanged.
  - New decal pipelines are extra records in the RTV list.
  - An old exe reading a cache written by the new one creates a few unused pipelines, but nothing breaks.
- **Cost:** only matching decal draws lose early-Z. Everything else compiles to byte-identical DXBC (checked below).

## Windows A/B results (2026-12-07, Dan's PC, RTX 4070 SUPER)
Built and run by the procedure below:
- SDK `v0.13.1-1-g3b14071` in `D:\matt-hazard\wt-sdk-depthbias`, with its own prefix. Its registry entry was removed, and the registry lists only the main SDK.
- Game: kbm port `05906d4` in `D:\matt-hazard\wt-db-port`.
- Launched with `tmp\launch-db.ps1` through the `matt-hazard-db` task. All runs: 16x aniso, 60 fps, frame stats, Dan's saves.
- Each run had a fresh cache root, seeded with the shared pipeline list for its path (`.aside-*` copies of earlier ones kept).

| Run | Path | Scale | Fix | TOFU labels | Pipelines at start | Created in | Lazy creations later | fps median (min) |
|-|-|-|-|-|-|-|-|-|
| `rtvfix-1x` | RTV | 1x | on | **solid** (Dan) | 3573 | **331 ms** | 47 | 60 (29) |
| `rtvfix-2x` | RTV | 2x | on | **solid** (Dan) | 3573 | **996 ms** | 41 | 60 (1) |
| `rov-2x` | ROV | 2x | n/a | solid (as before) | 844 | 3910 ms | 0 | 60 (1) |
| `rov-1x` | ROV | 1x | n/a | solid (as before) | 844 | 4149 ms | 0 | 59 (1) |
| Earlier `scale2-rov` (fully cold driver cache) | ROV | 2x | n/a | solid | 836 | **56 000 ms** | – | 60 |

- **The fix works.** The labels are solid on every facet at 1x and at 2x on the fast RTV path, matching ROV. The negative controls (`rtvoff-1x/2x`) were not run;
  they weren't needed, because the RTV flicker without the fix was already established (graphics.md, Run A0).
- **Black screen at start:** much shorter. RTV creates 4.2x as many pipelines (its blend state lives in the pipeline), but in under a second.
- **Caveat on the compile times:** these are cold for the game's pipeline cache, not for the NVIDIA driver cache.
  - The patched translator emits byte-identical DXBC for every non-decal pipeline, so most driver entries were warm. That's why ROV 2x took 3.9 s here against 56 s fully cold earlier.
  - RTV 2x had probably never been compiled before, so its 996 ms is close to a true cold figure.
  - Per pipeline that's 0.28 ms of wall-clock time (about 8 ms of thread time across the ~28 creation threads), against 67 ms wall-clock
    (about 1.9 s of thread time) for the fully cold ROV 2x run.
  - A fully cold A/B needs the driver cache disabled or cleared, which needs Dan's OK; it's not needed for the decision.
- **The `fps 1` minimum** is the first stats sample, 2 s after launch, during startup pipeline creation (`frame_ms 0.00`). Every log, old and new, has it.
  It is not a gameplay stall. The 32-36 fps stretch after it is the intro FMVs (30 fps video).
- **Gameplay:** 60 fps median in every run, including RTV 2x.
- **No new decal regressions reported** by Dan. The MSAA edge-speckle check (below) wasn't done as a deliberate close-up, so keep an eye on decal edges.

### Shadow finding (not caused by this change)
- Dan reported in `rtvfix-2x` that "some of the shadows on the items are very stark lines": a hard diagonal light/dark split across the red tub lids
  (`notes/screens/rtvfix-2x-shadows.png`, local only).
- **The same line is present in `rov-2x` and `rov-1x`** (Dan confirmed). So it's neither the depth-bias fix (ROV ignores it) nor the 2x scale.
  It's either the original game's look or an inaccuracy shared by both Xenia render paths.
- The fix can, in principle, apply to the VSM shadow-map draws. But it changes only the depth-test value, not the moments the shader writes, so it couldn't cause this. The A/B agrees.
- Follow-up is in the visuals backlog (shaders.md, T2.4).

### Recommended shipping defaults
```toml
# eatlead.toml (and the installer / settings-menu defaults)
[gpu.d3d12]
render_target_path = "rtv"
[gpu.xenos]
depth_bias_shader_offset = true   # the SDK branch default, set explicitly so it doesn't depend on the SDK build
texture_cache_memory_limit_render_to_texture = 128
[gpu]
resolution_scale_x = 2
resolution_scale_y = 2
anisotropic_override = 5          # 16x
[eatlead]
fps = 60
```
- **Why RTV:**
  - The same label fix as ROV.
  - Pipelines create in about 1 s instead of up to ~56 s cold.
  - Fixed-function blending instead of interlocked pixel shaders, which gives more GPU headroom for 2x/3x.
- **2x:** supersampled 1080p, and it holds 60 fps on the 4070S. 3x is still unmeasured on RTV, so offer it as an option, not the default.
- **Prerequisites:**
  - Dan decides how the port consumes a patched SDK (fork or submodule) and merges `eatlead/depth-bias-shader-offset` into it.
  - The installer ships the `rtv` pipeline list (installer.md §10), now built with this SDK.
- **Keep ROV selectable** as a fallback setting, in case a decal the fix doesn't cover shows up later.

### MSAA edge check (review D4: before shipping, not before merging)
**Why it's owed:**
- In the polygon-offset modes the shader writes one depth per pixel (pixel-rate `SV_Depth`). On an MSAA host render target that depth goes to every
  covered sample, while the fixed-function bias it replaces was per sample.
- On a sloped decal that relies mostly on the constant offset, a sample half a pixel from the centre can lose its depth test at triangle edges.
  That would show as speckle or jaggies along the decal's edges, including the inner edges between a label's triangles.
- Upstream ships the same mode off by default; we ship it on. The A/B only noted "no new decal regressions reported", not a deliberate close look.

**Test step (Dan's PC, under the PC lock, one run at a time):**
1. **Lock:** take `D:\matt-hazard\tmp\pc.lock` exclusively, as the overnight rules require. `launch-pre.ps1` shows how: `CreateNew`, write the worker
   name and time, release it in `finally`.
   - `launch-db.ps1` predates the rule and doesn't take the lock yet. Add the same block before using it, or run the variants through a
     lock-taking launcher.
2. **Builds:** the depth-bias build (`wt-db-port`), or the merged submodule build once PR #5 lands, whose built-in defaults are the same.
3. **Runs, each from the same save at the level 1 TOFU shelf:**
   - **E1:** `rtvfix-1x`, then **E2:** `rtvfix-2x`, both from the existing `launch-db.ps1` variants.
   - **E0 (reference):** `rov-2x` (per-sample depth).
4. **Shots:**
   - The camera within about 1 m of the tub labels, at a grazing angle (around 60-75° to the facet normal), so the depth slope across a pixel is large.
   - A still screenshot of each facet seam.
   - A second set with the camera slowly orbiting, recorded with Win+Alt+R.
   - Plus one sloped decal elsewhere, such as a floor sign or a bullet hole on a slanted surface.
   - **Who drives:** Dan, or the matt-hazard-kbm autoplay harness once it lands. A script can walk to the shelf, set the camera, wait and screenshot
     from the game's own frame.
5. **Compare** E1/E2 against E0 at 200-400% zoom, on the label outlines and the facet seams:
   - **Pass:** no speckle or broken edge pixels that E0 doesn't have.
   - **Fail:** in the polygon-offset modes, force sample-rate shading on MSAA render targets. That means declaring
     `SV_SampleIndex`, or the sample-rate input the translator already uses for float24, for those three modes when `msaa_samples != 1`.
     Do not skip MSAA draws: that could disable the fix on the very labels it exists for.
6. **Release** the lock and close the game. Record the result here and in review-sdk.md D4.

### MSAA edge check: result (2026-12-08, Dan's PC): **pass, no change needed**
**1. The game never draws a biased decal into an MSAA target.**
- The stored RTV pipeline lists record each pipeline's host MSAA sample count, depth function, bias and pixel shader modification. I decoded them
  (`PipelineStoredDescription`, 72 bytes, MSVC layout: every bit-field enum is `u32`) from four caches on the PC: the shared list, `rtvfix-1x`,
  `rtvfix-2x` and `skipcheck`. Each holds 3600-3620 pipelines.
- **Polygon-offset pipelines:** 41-47 of them (25-26 pixel shaders), **all 1x**. Every one is `GEQUAL`, with depth write off and the
  fixed-function bias zeroed, exactly as the patch intends. That check also confirms the decoding.
- **MSAA pipelines in the whole game:** 4, all 4x and all without a bias: `ALWAYS` depth fills with depth write on, three of them with no pixel
  shader. Every pipeline with a guest bias is 1x.
- **So the risk can't happen.** On a 1-sample target the pixel-rate `SV_Depth` is the one sample's depth, at the pixel centre, which is exactly what
  per-sample evaluation gives. The game's deferred shaders reference `veMSAASampleOffset`. Whatever those shaders do with it, none of their
  pipelines is a biased draw on a host MSAA target.
- **Coverage:** these caches hold what Dan and the workers have played: the front end and level 1 in several places. A later level could add an
  MSAA decal pipeline, so re-run the decoder (below) on the shipped pipeline list before release.

**2. Close-up captures confirm it (1x, frame captured by the autoplay harness from the game's own output).**
- **Setup:**
  - Launcher: `tmp\launch-d4.ps1` through the `matt-hazard-d4` task. It takes the lock and closes the game.
  - Game: a snapshot of the depth-bias + autoplay build, `D:\matt-hazard\wt-d4`.
  - Save: `run\user-d4`, a copy of the autoplay saves.
  - Each run gets its own seeded cache root.
- **Location:** not the TOFU shelf, which needs a route through combat that a blind script couldn't find in three tries. Instead, the crates at the
  start of level 1's alley, a few steps in. Their biohazard symbols and "FRAGGIE" labels are biased decals: with the fix off, half of the right
  crate's symbol vanishes, and the label breaks up. The camera looks at them straight on, then down at a grazing angle onto the crate top, then
  turned.
- **Runs:**
  - `crates-fix`: RTV with the fix.
  - `crates-off`: RTV without the fix.
  - `crates-rov`: ROV (per-sample depth), the reference.
  - Same script for each. 0 autoplay failures.
- **Pixel difference against ROV in the label regions** (mean grey level, and pixels off by more than 48):

  | Region | fix vs ROV | off vs ROV |
  |-|-|-|
  | Left biohazard (straight on) | 0.1, 0 | 0.1, 0 |
  | Right biohazard (straight on) | 0.1, 0 | 1.9, 0 (half the symbol missing) |
  | "FRAGGIE" label (grazing) | 0.3, 9 | **23.2, 5678** |
  | Biohazard pair (grazing) | 0.1, 0 | 5.7, 0 |

  - At 200-400% zoom, the fix's label outlines and the seams between their triangles match ROV, with no speckle or broken edge pixels.
  - The 9 pixels on the grazing label are the same order as two captures of the fix 0.3 s apart (90 pixels: animation and lighting).
  - A turned view (`c1`) differs by a one-pixel camera offset over the whole crop, edges and floor grain alike. That's timing, not decals.
  - The captures stay in the session scratchpad (game content).
- **Not run:** 2x captures. The pipeline list says the 2x run's decal pipelines are 1x too, and the harness captures the guest frontbuffer at
  1280x720 anyway.

**Follow-up:** none needed for the shipping defaults. If a future level adds an MSAA decal pipeline, the fix is the one in step 5 (sample-rate
shading for the three polygon-offset modes when `msaa_samples != 1`). The decoder is a 20-line Python script. Each 72-byte record follows a
12-byte header:
- `pixel_shader_modification` is the u64 at byte 32, and its bits 46-48 are the depth-stencil mode (4-6 = polygon offset).
- The u32 at byte 48 holds host MSAA in bits 11-12 (samples = 1 << value) and the depth function in bits 14-16.

## Verified on Linux (headless)
The D3D12 backend can't run or even build on Linux: the Linux game uses Vulkan, and the DXBC translator is compiled only into the D3D12 module.
**So "pipelines are built" and "the modification is applied to the biased draws" can only be shown on Windows.** Here is everything short of that.
All harnesses live in the session scratchpad. None of them, nor their outputs, are in the repo, because they process the local shader cache (game bytes).
1. **No regression (DXBC translator harness, built from both trees):** every pixel shader in the local cache (26) was translated with each
   existing depth mode, on RTV 1x, RTV 2x and ROV 1x. **All 312 translations are byte-identical to v0.13.1.**
2. **The new modes emit the right code:** all 546 translations succeed. On RTV, each non-depth-writing shader (24 of 26) gains:
   - a coarse ddx/ddy of `SV_Position.z` at shader start (before guest flow control or kill)
   - `max` of the two, then `if front_face mad(·, cb0[16].x, cb0[16].y) else mad(·, cb0[16].z, cb0[16].w)`, then `add oDepth`
   - an `SV_Depth` output (never `SV_DepthLessEqual`, since the bias can raise depth)

   `cb0[16]` is `edram_poly_offset_front/back`; the offsets were checked against the struct. The 2 depth-writing shaders are unchanged.
   ROV output is identical across all modes.
3. **The draw-selection helper** `GetHostDepthPolygonOffsetIfNeeded` has 15 unit checks:
   - LEQUAL/GEQUAL accepted; LESS, stencil, alpha-to-mask, no colour, non-polygon, offset disabled and zero offsets rejected
   - float24 offset halved, slope not halved, front-only handled

   **Mutation tested:** removing the float24 halving, removing the stencil exclusion, or accepting LESS each turns the checks red.
4. **The D3D12 files** (`command_processor.cpp`, `pipeline_cache.cpp`) pass a syntax-only compile for Windows against DirectX-Headers, with the same
   error set as unmodified v0.13.1. The only errors are mingw ABI quirks in untouched lines. **Planted errors in the new code are caught**, so the check is real.
5. **Independent review** of the commit against the upstream diff: no defects. It confirmed:
   - the emitted DXBC is equivalent to upstream
   - no path gives a double bias or stale constants, including async/placeholder pipelines and pipelines rebuilt from `.xpso` at startup
   - not bumping `kVersion` is safe, because bit 48 was always zero

   **One risk:** MSAA edges (see "MSAA edge check" below). An old exe reading a new cache wastes a little startup time but renders correctly.
6. **Not done:** a full Linux SDK and game build. It would never compile or run the changed code, and the box was at load ~22.
   The new setting's command-line registration is first exercised by run V1 below (check the log for `unknown setting`).

## Windows A/B test (for the manager to schedule; nothing has been run on the PC)
**Prerequisites:**
- Dan's OK, and matt-hazard-kbm finished with the PC.
- No other worker building in `D:\matt-hazard\port` or launching the game.
- Everything below uses **separate directories**, so the kbm, fps and other builds and the shared `run\cache` are untouched.

### 1. Get the patched SDK onto the PC (a separate copy; never touch `D:\matt-hazard\tools\rexglue-sdk`)
```powershell
robocopy D:\matt-hazard\tools\rexglue-sdk D:\matt-hazard\tools\rexglue-sdk-depthbias /E /XD out /NFL /NDL
```
Then copy the 10 changed files from this box over the copy, at their relative paths (the list is in `depthbias-files.sha256`):
```bash
cd /srv/apps/matt-hazard-wt/sdk-depthbias
for f in $(awk '{print $2}' ../depthbias-files.sha256); do
  scp "$f" "<user>@<windows-pc>:D:/matt-hazard/tools/rexglue-sdk-depthbias/$f"; done
```
Check them on the PC: each `(Get-FileHash <file>).Hash` must equal the list. The PC copy is v0.13.1, so this is exactly the commit.

### 2. Build and install the SDK, then UNREGISTER it
In the VS 18 dev shell (as `tmp\build.ps1` does), at `-j12`:
```powershell
cd D:\matt-hazard\tools\rexglue-sdk-depthbias
cmake --preset win-amd64
cmake --build out/build/win-amd64 --config Release --target install -j 12
```
**Required:** `install` registers the prefix in `HKCU\Software\Kitware\CMake\Packages\rexglue`.
With two 0.13.1 entries, every other build's plain `find_package(rexglue 0.13.1)` could silently pick up this test SDK. Remove the entry at once:
```powershell
$k = 'HKCU:\Software\Kitware\CMake\Packages\rexglue'
(Get-Item $k).Property | Where-Object { (Get-ItemPropertyValue $k $_) -like '*rexglue-sdk-depthbias*' } |
  ForEach-Object { Remove-ItemProperty $k $_ }
(Get-Item $k).Property | ForEach-Object { Get-ItemPropertyValue $k $_ }   # must list only ...\tools\rexglue-sdk\out\install\win-amd64
```

### 3. Build the game against it (a separate source copy, because codegen writes into `port\generated`)
- Copy this box's current `port/` (the revision the current test exe uses) to `D:\matt-hazard\port-depthbias`,
  excluding `generated/`, `out/` and `run/`.
- In the dev shell:
```powershell
cd D:\matt-hazard\port-depthbias
cmake --preset win-amd64 -Drexglue_DIR=D:/matt-hazard/tools/rexglue-sdk-depthbias/out/install/win-amd64/lib/cmake/rexglue
cmake --build out/build/win-amd64 --config Release -j 12
```
- Check that `out\build\win-amd64\CMakeCache.txt` has `rexglue_DIR` pointing at `rexglue-sdk-depthbias`.
- Exe: `D:\matt-hazard\port-depthbias\out\build\win-amd64\Release\eatlead.exe`. Don't copy any `eatlead.toml` into that folder; all settings below are flags.

### 4. Runs
**Base args for every run:**
```
--title.game_root=D:\matt-hazard\game\disc --gpu.driver=d3d12 --app.user_root=D:\matt-hazard\run\user
--app.log_root=D:\matt-hazard\run\logs-depthbias --eatlead.log_frame_stats=true --gpu.anisotropic_override=5
--app.cache_root=D:\matt-hazard\run\cache-db-<RUN>
```
- **Each run gets its own empty `cache-db-<RUN>`.** That way no run inherits another's pipeline list or pollutes the shared cache.
- **Route for each run:** title, then level 1, walk to the TOFU shelf (first warehouse room), hold still for 5 s, slowly orbit the tubs for 10 s,
  then the first firefight for about 30 s, then quit. Record with Win+Alt+R.

**Visual A/B:**

| Run | Extra args | Expect |
|-|-|-|
| **V1** | `--gpu.d3d12.render_target_path=rtv --gpu.xenos.depth_bias_shader_offset=true` | **Labels solid on every facet, from every angle** (as ROV did in Dan's Run A). The log must have **no** `unknown setting 'gpu.xenos.depth_bias_shader_offset'` warning. The old SDK only warns (`app.cpp:491`), so that warning means the build picked up the wrong SDK |
| **V0** (negative control) | `--gpu.d3d12.render_target_path=rtv --gpu.xenos.depth_bias_shader_offset=false` | Labels drop out per facet again, as in the original bug. **V1 clean plus V0 flickering proves the fix is what fixed it** |
| **V2** | V1 plus `--gpu.resolution_scale_x=2 --gpu.resolution_scale_y=2` | Solid labels at 2x |
| R1 / R2 (reference) | `--gpu.d3d12.render_target_path=rov`, at 1x and then 2x | Solid labels (already confirmed by Dan). The fps baseline |

**Also look for:** new z-fighting or halos on other decals, such as blood, bullet holes and signs (the fix applies to all matching decals); shadows,
the HUD, and the menus at both scales. Compare against R1/R2.

**MSAA edge check (the review's one real risk):**
- In this mode the pixel shader writes **one depth per pixel**. On an MSAA target, fixed-function bias was per sample.
- If the game draws its G-buffer with 2x MSAA (the deferred shaders reference `veMSAASampleOffset0/1`), decal triangle edges could show
  **speckle or jaggies**, including the internal edges between a label's triangles.
- In V1 and V2, zoom the recording on the label edges, and on the facet seams of a still frame, and compare with R1/R2.
- If speckle shows, the fix is a follow-up: force sample-rate shading for `kPolygonOffset` on MSAA targets. Do **not** just skip MSAA draws;
  that may disable the fix on the very draws it's for. Upstream has the same limitation but ships the setting off.

**Cold-compile A/B, at 3x.** Neither path has ever been compiled at 3x on the PC, so both start cold in the NVIDIA driver cache, a fair comparison.
Dan's earlier 1x and 2x runs warmed both paths. The patched translator emits byte-identical DXBC for the old modes, so those caches still count as warm.
- Seed each run's cache with Dan's existing list for that path:
  copy `D:\matt-hazard\run\cache\shaders\shareable\445007EB.xsh` plus `445007EB.rov.d3d12.xpso` (C1) or `445007EB.rtv.d3d12.xpso` (C2)
  into `cache-db-<RUN>\shaders\shareable\`.
- **C1:** `--gpu.d3d12.render_target_path=rov --gpu.resolution_scale_x=3 --gpu.resolution_scale_y=3`
- **C2:** `--gpu.d3d12.render_target_path=rtv --gpu.xenos.depth_bias_shader_offset=true --gpu.resolution_scale_x=3 --gpu.resolution_scale_y=3`
- From each log, take `Created N graphics pipelines ... from the storage in X milliseconds`, and compute X/N **per pipeline**. The RTV list has more,
  simpler pipelines (2961 vs 836), so compare ms per pipeline and total seconds. Then play the route and record fps.
- **C2b:** run C2 again with the same cache. It should be warm, under 1 s, which confirms C2 was really cold.
- **Expectation, unconfirmed:** RTV is far cheaper per pipeline than ROV's ~1.9 s thread-time, and RTV fps at 3x is higher than ROV's.

**What to record for each run** (from the log and the frame stats):

| Run | Path | Scale | Fix | Labels solid? | Other decals OK? | Pipelines created at start / ms | fps warehouse | fps firefight |
|-|-|-|-|-|-|-|-|-|

**Log checks for each run:**
- No `translation failed` and no `Failed to translate`.
- No D3D12 device-removed errors.
- Under `--log.level=debug`, RTV runs show `Created a WxH ... render target` lines.

### 5. Decide
- **V1 solid, V0 flickering, no new decal problems, and C2 compiles faster or runs faster than C1:** make RTV with the fix the shipping default.
  - This needs a decision on how the port consumes a patched SDK (fork or submodule; Dan's call).
  - The installer ships the `rtv` list, not `rov` (installer.md §10).
- **V1 still flickers:** the label draw doesn't match the narrow filter. It might use stencil or LESS, or carry no polygon offset at all.
  Capture one frame in RenderDoc or PIX and check the label draw's `RB_DEPTHCONTROL` and `PA_SU_SC_MODE_CNTL` before widening the filter.
- **V1 fixes the labels but other decals regress:** keep the setting, but scope it narrower, or keep ROV for now.

## Cleanup after the test
The actual run used different paths from the plan above:
- `D:\matt-hazard\wt-sdk-depthbias`: the SDK copy with git metadata (a shared clone of `tools\rexglue-sdk` plus a bundle of `3b14071`)
- `D:\matt-hazard\wt-db-port`: the kbm port build
- `D:\matt-hazard\tmp\depthbias*`: staging and logs, plus `tmp\launch-db.ps1`, `tmp\db-results.ps1`, `tmp\db-next.txt`
- the scheduled task `matt-hazard-db`
- `run\cache-db-*` (including `.aside-*`) and `run\logs\db-*`

Keep them until the SDK branch is merged and the shipping build replaces them. Then delete them, and confirm the registry key lists only the original SDK
(it did after the build: `041d7200…` → `tools\rexglue-sdk`).
