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
- Delete `D:\matt-hazard\tools\rexglue-sdk-depthbias`, `D:\matt-hazard\port-depthbias`, `run\cache-db-*` and `run\logs-depthbias` when done.
- Confirm the registry key lists only the original SDK.
