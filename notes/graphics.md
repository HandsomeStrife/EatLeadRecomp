# Graphics: crate decal flicker + HD/4K plan (2026-12-07)

Static analysis only. I did not launch anything on Dan's PC. The captures were copied read-only from
`%USERPROFILE%\Videos\Captures`. The SDK source read is `tools/rexglue-sdk` v0.13.1 (commit 0834472).

---

## JOB 1: crate label flicker

### What the recording shows
Files are in `notes/screens/`: `cap-180150.mp4`, `cap-180202.mp4`, `cap-180207.mp4` (1080p, 3-13 s each) and
`cap-180144.png`. Extracted frames are in `notes/screens/frames/`, most usefully `cap-180207-tubs.png`
(the tubs at 4 fps) and `zoom-right-tub.png`.

- The surfaces are the octagonal **TOFU tubs** on the warehouse shelf in level 1, not crates.
  The label ("suzuki's / TOFU / SILKEN STYLE") is a separate decal layer over a plain white tub.
  Where the label is missing you see clean white underneath, never garbage.
- **Labels vanish one whole facet at a time.** With the camera still, the right tub shows "TO" and the "FU"
  facet is blank, or "SILKEN" with "STYLE" gone. Every cut runs along a vertical facet edge of the octagon.
  The pattern stays fixed for seconds while the camera is still and changes when the camera moves.
  In one frame (a camera cut) the whole label is gone.
- It is not per-pixel noise, there are no stripes, and nothing changes between frames while the camera is static.
  That rules out a race, async shader compilation as the main cause, and random precision noise.
  The result is deterministic per triangle and depends on the view angle.

### Diagnosis (code-level; the runtime check is in the test plan)
**Most likely cause: the guest's polygon offset (depth bias) comes out too small on the D3D12 host render target path.**
That leaves a coplanar label draw tied with or behind the tub. Dan's leading guess was right in kind,
but the root cause is the bias unit conversion, not the 24-bit format alone.

1. On an NVIDIA adapter, D3D12 uses the **host render target (RTV) path** (`D3D12RenderTargetCache::Initialize`,
   `src/gpu/xenos/d3d12/render_target_cache.cpp:150-167`; ROV is only picked automatically on Intel).
   Guest D24FS8 (float24) depth is stored as host `D32_FLOAT`. The depth range is **halved to [0, 0.5]**
   (`full_float24_in_0_to_1`, `src/gpu/xenos/draw_state.cpp:267-274`, passed `host_render_targets_used`
   from `d3d12/command_processor.cpp:2318`).
2. The guest polygon offset becomes a fixed-function integer `DepthBias`
   (`d3d12/pipeline_cache.cpp:1308-1316`, `draw_state.h:121-148`) with the factor 2^21 ×8, i.e. 2^24.
   For a float depth buffer, D3D12 applies `DepthBias × 2^(exponent(max z) − 23)`.
   The factor is only right when host z is in [0.5, 1). Host z is never there, because step 1 halves it,
   so **the constant bias is at most ½ of the guest's and halves again for every lower octave of depth**.
3. The slope-scaled part *is* translated correctly. So facets seen obliquely, which have a large depth slope,
   still get enough total bias and keep their label. Facets facing the camera rely on the constant term,
   which is now too small, so they lose the depth test. **That is exactly the facet-by-facet,
   view-dependent pattern in the frames.**
4. Xenia has the same bug and has fixed it twice, after ReXGlue forked:
   - xenia-canary PR **#1131** (merged 2026-08-04) adds `depth_bias_shader_offset`. On the host RT path it
     applies the polygon offset in the pixel shader for decal-style draws (LEQUAL/GEQUAL, colour writes,
     no stencil) and halves the offset for float24. It says it fixes "Z-fighting in games that rely on tiny
     depth bias values that host fixed function depth bias cannot reproduce reliably".
   - xenia-canary PR **#1289** (merged 2026-10-13) fixes it on Vulkan with `VK_EXT_depth_bias_control`.
     Its write-up gives the same unit analysis as step 2 (blood decals in 4D5307D5).
   - ReXGlue v0.13.1 has neither: there is no `depth_bias_shader_offset`, and no `depth_bias_control` in the Vulkan backend.
     **Switching to Vulkan will not fix this.**
5. Other causes I checked and consider unlikely:
   - **Vertex position invariance between two shaders:** the DXBC translator never sets `refactoringAllowed`
     (`dxbc_translator.cpp:2660`), so FXC/driver FMA contraction is not allowed.
   - **Float24 precision loss on EDRAM ownership transfer:** this would give per-pixel speckle, not clean
     facets. `depth_transfer_not_equal_test` (on by default) also preserves host depth across transfers.
   - **Async pipeline compile:** this would drop the whole label briefly, not hold one facet missing for seconds.
     It may explain the single all-missing frame.
   - The depth-bias translation itself is byte-for-byte upstream Xenia, so this is not a ReXGlue regression.
     It is an inherited Xenia limitation.

**Caveat:** I can't see guest register state offline. That the label draw actually enables
`poly_offset_front_enable`, rather than relying on plain LEQUAL with identical geometry, is inferred from the
pattern, not observed. Test A below settles it: the ROV path applies the exact guest bias and float24 depth
in the pixel shader (`dxbc_translator_om.cpp:198-205`).

### Proposed fix (in order)
1. **Immediate, config only:** `--gpu.d3d12.render_target_path=rov`. The RTX 4070 SUPER reports
   "Rasterizer ordered views: yes" in `run/logs/eatlead_001.log`. This gives exact Xenos depth and bias.
   The cost is GPU time; ROV is slower than RTV, and much slower with resolution scaling.
   Fine at 1x on a 4070S. It may not be fine at 3x (4K) and still hold 60 fps, so measure it.
2. **Proper fix, SDK patch:** backport canary #1131's `depth_bias_shader_offset` to the D3D12 RTV path
   (`draw_state::GetHostDepthPolygonOffsetIfNeeded`, a new `DepthStencilMode::k*PolygonOffset` pixel shader modification,
   and zeroing the fixed-function bias for those draws). Expose it as `gpu.xenos.depth_bias_shader_offset`,
   default on for this title. Effort: about 1-2 days (DXBC translator plus the plumbing in pipeline_cache and
   command_processor), medium risk, and it needs the SDK-edit freeze lifted.
   Alternative that is simpler but blunter: scale the constant `DepthBias` by `2^(−1 − exponent(typical host z))`.
   The proper per-primitive fix needs the shader path anyway, so I don't recommend this.
   Also worth reporting upstream to rexglue-sdk, because every ReXGlue title on NVIDIA/AMD inherits it.
3. Vulkan, if it's ever the shipping backend: also backport #1289 (`VK_EXT_depth_bias_control`).

### Windows test plan (for the manager to schedule; I have not run any of it)
Prerequisite: Dan has the game closed. Use the Release exe that is current at test time,
either `win-amd64` or matt-hazard-fps's `win-amd64-fps`. Note that `launch.ps1` now points at the `-fps` build.
Use the same base args as `launch.ps1`, and append one variant per run. Each run: load level 1,
walk to the TOFU shelf (the first warehouse room), hold the camera still for 5 s, then orbit slowly, and record with Win+Alt+R.

| Run | Extra args | Expect if the diagnosis is right |
|---|---|---|
| A0 | none (baseline) | Labels drop out per facet (reproduces the bug) |
| A | `--gpu.d3d12.render_target_path=rov` | Labels solid on every facet, from every angle. **This is the decisive run.** |
| B | `--gpu.xenos.depth_float24_convert_in_pixel_shader=true --gpu.xenos.depth_float24_round=true` | Probably no change, because the bias is still fixed-function. If it does fix it, the cause is float24 transfer precision, not bias. |
| C | `--gpu.driver=vulkan` | Same bug as A0, since Vulkan has the same conversion. If C is clean, the D3D12 analysis needs revisiting. |
| D | `--gpu.xenos.async_shader_compilation=false` | Per-facet bug unchanged; the one-frame "whole label gone" may disappear |

- Note FPS (eatlead.log_frame_stats) on A0 and A, which gives the ROV cost.
- Settings are `kInitOnly`/restart-only, so each variant needs a fresh launch.
  If a CLI flag is rejected for a not-yet-registered owner, put it in `eatlead.toml` next to the exe instead.
- Check `run\logs\eatlead_NNN.log` for "reducing to"/render-target warnings. With `--log.level=debug`, the RTV path logs
  "Created a WxH ... render target" lines and ROV does not, which confirms the path took effect.

---

## JOB 2: HD/4K quality plan

### Facts that shape everything
- **Guest backbuffer is hard-coded to 1280x720** (`D3DPRESENT_PARAMETERS` in `0x8214EC00`, see 60fps.md §2).
  `ui.video_mode_*` / `ui.resolution` only changes what the console *reports*. The game won't render more pixels,
  and EDRAM (10 MB) wouldn't fit a 1080p colour+depth target without predicated tiling anyway.
  **All resolution increase has to come from host-side draw resolution scaling.**
- **Vicious Engine renders deferred.** `RenderConfig/0000000100000001.rcfg` (a serialised `eRendererConfig`
  with embedded ps_3_0/vs_3_0) references `veDeferredBuffer0-4`, `veMSAASampleOffset0/1`, `veLightShadowBuffer/Cube/Projection`,
  `veLightCSMFade01` (cascaded sun shadows), `vesunlightshadow`, a bloom chain
  (`vebloombrightpass → downsample → downsample2 → horizontal/vertical`), `DOFFocalDistance/Range`, fog, and `TransitionAmount`.
  So expect resolves into several G-buffers, half/quarter-res bloom buffers, shadow maps and cube shadows. Those are the classic
  places resolution scaling breaks in Xenia.
- The host GPU (RTX 4070 SUPER) reports 40 VA bits per resource and tiled resources tier 4, so
  `ClampDrawResolutionScaleToMaxSupported` (`d3d12/texture_cache.cpp:1022`) won't clamp. The hard cap is
  `kMaxDrawResolutionScaleAlongAxis = 7` (`pipeline/texture/cache.h:54`). The docs claim 1-8, but 8 is clamped to 7.

### 1. Internal resolution scaling: `gpu.resolution_scale_x/y`
Present in ReXGlue (the Xenia `draw_resolution_scale` equivalent), restart required.
**3x3 = 3840x2160, i.e. native 4K from the 720p guest.** On Dan's 1080p screen, 2x2 (2560x1440) gives
supersampled 1080p, and 3x3 gives 4K downsampled.
- Cost: the EDRAM buffer becomes 10 MB×scale² (90 MB at 3x). Scaled-resolve memory is committed on demand.
  Raise `gpu.xenos.texture_cache_memory_limit_render_to_texture` (default 24 MB) to ~128+ at 3x.
- Polygon offset slope is already multiplied by the scale (`pipeline_cache.cpp:2567-2570`), so scaling
  makes the Job 1 bug no worse, but it doesn't fix the constant term either.
- **What typically breaks (Xenia experience, and how it maps to this engine):**
  - *Bloom/DOF downsample chain*: half-pixel offsets and texel-size constants (`veTexelSize`, `veInvFpTexCoord`) are
    computed by the game for 720p, so you get shimmer, offset or doubled bloom, or a thin edge line. Knobs:
    `gpu.xenos.resolve_resolution_scale_fill_half_pixel_offset`, `gpu.d3d12.draw_resolution_scaled_texture_offsets`.
    The real fix is canary PR #1107 `draw_resolution_scale_threshold` (keep sub-resolution post buffers unscaled),
    which ReXGlue doesn't have. The alternative is a game hook that rescales `veTexelSize`.
  - *CPU readback of resolves* (auto-exposure or luminance, picking, the screenshot/save thumbnail):
    `gpu.xenos.readback_resolve=none` by default, so the CPU sees stale data whether scaled or not. If exposure
    pumps or sticks, try `fast` and then `some`.
  - *Shadow maps*: these are scaled too, which is a free quality gain (sharper shadows). But PCF kernels written in texels get
    narrower, so edges look harder or more aliased, and any game-side constant bias in texel units may cause acne.
  - *Lines and points*: never scaled (xenia #2215). If the HUD crosshair or debug lines use line primitives they stay 1 px thin.
  - *UI/HUD*: drawn in 1280x720 guest space and rasterised at scale, so it comes out sharper for free. Bitmap font textures
    stay at their authored resolution (the texture pack, §4, fixes that).
  - *Flicker of water/sky at 2x* (xenia #2091, MW2/Sonic 06/SCDA) is a known class of bug. Watch for it.
- **Effort:** none to try (a cvar). Fixing breakage: from 0 to several days per effect.
  **Risk:** low to try, medium to ship. **Gain:** the largest single visual upgrade by far.

### 2. Anisotropic filtering: `gpu.anisotropic_override`
Already **on by default at 3 (4x)**. It overrides only trilinear or bilinear mipmapped, linear min/mag samplers
(`d3d12/texture_cache.cpp:925-929`), so UI and point-sampled textures are left alone. Set it to **5 (16x)**.
Effort: none. Risk: very low (rarely makes a post-process sampler with mips look off). Gain: high on floors and shelves at grazing angles.

### 3. Anti-aliasing
- The guest's own MSAA (if it uses 2x/4x; `veMSAASampleOffset0/1` suggests 2x for deferred edges) is emulated natively
  (`gpu.xenos.native_2x_msaa=true`).
- `gpu.xenos.swap_post_effect=fxaa | fxaa_extreme`: cheap, slightly blurs the HUD and text. Effort: none. Gain: low-moderate.
- **Supersampling via resolution scale** (2x on a 1080p panel, 3x on 1440p) is the best AA available. It costs GPU time, nothing else.
- Forcing host MSAA on a deferred G-buffer isn't feasible (guest-controlled EDRAM layout). Skip it.
- Recommendation: SSAA via scale, and FXAA off unless running at 1x.

### 4. Widescreen / UI scaling
- The game is 16:9-native (1280x720), so 16:9 at any resolution needs nothing.
  `gpu.xenos.present_letterbox=true` keeps 16:9 on other monitor shapes.
- **Ultrawide (21:9/32:9):** needs (a) a hook on the camera projection (horizontal FOV / aspect) and (b) the guest
  backbuffer staying 16:9 width-wise. Since the backbuffer is fixed at 1280x720, true ultrawide would need the
  game's backbuffer and render targets widened, which EDRAM size makes risky. **Not recommended** unless Dan specifically wants it.
- HUD safe-area: `gpu.xenos.present_safe_area_*` is for presentation. HUD layout stays 720p-anchored, which is fine at 16:9.
- Effort: none (16:9). Ultrawide: 1-2 weeks, high risk, low gain for a 2009 TPS.

### 5. Texture dump and replacement pipeline (HD packs from a mods folder; the disc is never touched)
ReXGlue has no texture dump or replace support (Xenia never shipped one either). Two places to put it:

**(a) GPU texture cache layer (recommended).** This is where Dolphin/PCSX2/RPCS3-style packs live.
- Hook point: `TextureCache::LoadTextureData` / `CommitPreparedTextureLoad` (`pipeline/texture/cache.cpp:709`).
  At that point the guest base+mip data in shared memory is known, along with its `TextureKey` (format, dims, tiling, endianness).
- **Identity:** XXH3 of the *untiled* guest bytes (base + mips) plus format/dims, which is stable across runs and addresses.
  Name files `<hash>_<w>x<h>_<fmt>.dds` under `{app.root}/mods/textures/eatlead/`.
- **Dump mode** (`gpu.texture_dump=true`): on first load of each unique hash, write a DDS (BCn passthrough for DXT1/3/5/DXN;
  convert 8888 and others) to `{app.cache_root}/texture_dump/`. Skip render-to-texture results (`scaled_resolve` /
  resolved-from-EDRAM textures) and anything the CPU rewrites per frame (video, procedural), keyed off the write-watch.
- **Replace mode:** when a hash has a pack file, create the host texture from the DDS (any size, its own mip chain)
  instead of untiling guest memory. Sampling uses normalised coordinates, so a 4x larger texture just works for
  2D/cube. Exceptions are unnormalised fetches, texel-offset fetches and `veTexelSize`-style constants,
  which are rare for material textures. Keep the guest-size `Texture` object for the cache bookkeeping and invalidation.
- Use a load-time index (hash → path) built at startup, plus an optional async loader so large packs don't hitch.
- Effort: about 1-2 weeks for dump+replace on D3D12 (plus Vulkan if needed). Risk: medium (format edge cases, invalidation
  when the game streams textures into reused memory). Gain: high *if* someone makes a pack. Making the pack (an AI upscale of
  dumps, then manual fixes to labels and fonts) is the real cost and is outside engineering.
- Requires SDK edits, or a ReXGlue extension point we upstream. Ask whether rexglue-sdk wants a `TextureProvider` hook.

**(b) Engine/file layer.** Overlay a `mods/` directory onto the VFS so the game loads modded `Regions/*.rgn` /
`Maps/*.map` packages. This needs reversing the Vicious Engine package and texture format (Regions alone is 4.1 GB),
and the 360 memory budget (`runtime.title_memory_mb` 480) caps how big textures can get. It's more work and less headroom
than (a). Only worth it for non-texture mods.

### 6. Engine-side knobs via hooks (REX_HOOK / mid-function hooks)
These need RE in `recomp/image.bin`, the same way the 60fps work found its settings object (`[0x8244DD9C]`):
- **LOD / draw distance / streaming distance**: find the LOD bias or distance thresholds (likely floats in
  `eRendererConfig` or the per-map config) and scale them. Gain: moderate (less pop-in). Effort: 2-5 days of RE. Risk: low-medium
  (CPU cost is trivial on PC. Watch the guest memory budget if more stays streamed in).
- **Shadow distance / cascade splits** (`veLightCSMFade01`, sun shadow): push the cascades further. Shadow *map resolution*
  is better raised by host resolution scale, because guest-side larger shadow maps hit the 10 MB EDRAM limit.
  Effort 2-4 days, risk medium (cascade seams).
- **Post FX toggles** (`BloomAmount`, `BloomCutoff`, `DOFFocal*`, `DamageDesaturate` exist as named fields in eRendererConfig):
  cheap to expose as cvars once the config object is located. They also act as an escape hatch if bloom breaks under scaling.
- **Do not** try to change the backbuffer size or MSAA type in `CreateDevice` (0x8214EC00): EDRAM/tiling breakage, for little gain over host scaling.

### Recommended order
| # | Item | Effort | Risk | Visual gain |
|---|---|---|---|---|
| 1 | Fix Job 1 (ROV now, then the #1131 backport) | cvar / 1-2 d | low / med | fixes a visible bug |
| 2 | `gpu.anisotropic_override=5` | cvar | very low | high |
| 3 | `gpu.resolution_scale_x/y=2`, then 3, with a play-through checklist (bloom, DOF, shadows, exposure, HUD, menus, FMV) | cvar + triage | low-med | **very high** |
| 4 | Fix what #3 breaks: half-pixel/texel knobs, then `readback_resolve`, then a #1107 threshold backport or a `veTexelSize` hook | 0-5 d | med | needed to ship #3 |
| 5 | Ship defaults in `eatlead.toml` (scale 2, aniso 16x, and the right RT path) | hours | low | — |
| 6 | Texture dump tool (the dump half of §5a) | ~1 w | med | enables packs |
| 7 | Texture replace + a pilot pack (labels, HUD font) | ~1 w + art | med | high |
| 8 | Engine knobs: LOD/draw distance, shadow cascades, post FX toggles | 1-2 w RE | low-med | moderate |
| — | Ultrawide | 1-2 w | high | low (skip) |

### Test plan for #2/#3 (after Job 1's runs; same launch method)
1. `--gpu.anisotropic_override=5`: compare the warehouse floor and shelves at grazing angles.
2. `--gpu.resolution_scale_x=2 --gpu.resolution_scale_y=2`, then `=3` (restart each time). Per run: title menu, the level 1 warehouse,
   a firefight (muzzle bloom), a cutscene, the pause menu, and an area with sun shadows. Record with Win+Alt+R.
   Note FPS from frame stats and look for "reducing to" in the log.
3. If bloom or DOF look offset: retry with `--gpu.xenos.resolve_resolution_scale_fill_half_pixel_offset=false`, and separately
   with `--gpu.d3d12.draw_resolution_scaled_texture_offsets=false`.
4. If exposure looks stuck or wrong: `--gpu.xenos.readback_resolve=fast`.
5. Combine with `--gpu.d3d12.render_target_path=rov` at 3x to measure ROV+scale cost. This decides whether ROV can be the
   shipping Job 1 fix or whether the #1131 backport is required.

### Sources
- xenia-canary PR #1131 (depth_bias_shader_offset): https://github.com/xenia-canary/xenia-canary/pull/1131
- xenia-canary PR #1289 (Vulkan depth bias units): https://github.com/xenia-canary/xenia-canary/pull/1289
- xenia-canary PR #1107 (draw_resolution_scale_threshold): https://github.com/xenia-canary/xenia-canary/pull/1107
- xenia #2091 (flicker at 2x), #2215 (lines not scaled): https://github.com/xenia-project/xenia/issues/2091, https://github.com/xenia-project/xenia/issues/2215
- No Xenia compatibility report exists for Eat Lead (445007EB).
