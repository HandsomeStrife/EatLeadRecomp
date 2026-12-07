# Shaders: compile stalls, and modern visual techniques (2026-12-07)

Research and design only. No code was changed, nothing was built, and nothing ran on Dan's PC.
Sources:
- the SDK source in `tools/rexglue-sdk` (v0.13.1, commit 0834472)
- Dan's four Windows logs in `notes/logs/`
- the Linux run cache in `port/run/cache/`
- string and CTAB scans of `game/disc/RenderConfig/0000000100000001.rcfg`, run locally. No shader bytes are copied into this file or the repo.

This builds on `notes/graphics.md` (resolution scale, ROV, decal flicker) and `notes/installer.md` §10
(the shipped pipeline list and the "Optimising shaders" screen). It does not repeat them.

---

## Key findings

1. **The stall comes from the NVIDIA driver compiling ROV pipelines, not from ReXGlue, and adding threads won't help.**
   Dan's cold run at 2x on the ROV path created 836 pipelines in 56.0 s on **28 creation threads** (28 distinct thread IDs in
   `scale2-rov-194342_001.log`). That works out to about **1.9 s of driver time per pipeline**. Translating ucode to DXBC took 25 ms in total.
   A thread pool already scales to ¾ of the logical cores (`pipeline_cache.cpp:159-166`).
2. **Resolution scale is baked into the DXBC as literal constants.**
   - It appears in `dxbc_translator.cpp:510-568`, `dxbc_translator_fetch.cpp:747-920` and `dxbc_translator_om.cpp:37/495/1080`.
     That covers ROV EDRAM tile addressing, texture-offset correction, param-gen and memexport.
   - So nearly every shader's bytes change with the scale, and the driver's own cache misses.
   - The **`.xpso` pipeline list does not depend on the scale.** `PipelineDescription` has no scale field, and the storage version
     doesn't include it. One shipped list covers every scale; only the driver compile goes cold.
3. **The game labels its own shaders.** Every engine shader in the `.rcfg` keeps its XDK constant table (CTAB, compiler `2.0.7978.0`),
   which names its uniforms and technique. This makes ReXGlue shader hashes nameable, and that is what makes shader replacement practical (see T2.4).
   The full engine shader set:
   - **Deferred G-buffer, 5 targets.** `veDeferredBuffer0-4`: 0 = diffuse, 2 = normal, 3 = specular, 4 = depth (`vedepth` reads
     Buffer4 plus `veViewportToCamera`). There are debug views for each (`vediffuse`, `venormal`, `vespecular`, `vedepth`).
   - **Lights as deferred passes.** `veomnilight`, `vespotlight`, `vedirlight`, `vesurfacelight`, `vedualsurfacelight`,
     `vespotomni*` and `veellipsoidattenuation`, each with `…proj` (projected texture) and `…vsm` variants.
   - **Shadows are variance shadow maps (VSM).** The light shaders use `veVarianceBias` and `veLightBleedBias`, and there are
     separable blur passes (`ve_omnishadowblur_pass1/2`, `ve_spotlightblur_fast`).
     The sun uses cascades (`veLightCSMFade01/23`) in three tiers: `vesunlightbakedshadow`, `vesunlightloresshadow` and `vesunlighthiresshadow`.
   - **HDR pipeline:** `veclearfloat16`, then `vedownsampleoutput` (samples `veHDRTexture`), then
     `vecolorremap_runtime` (colour grading with two LUT textures and a blend factor, `veColorRemapTex0/1`, `veColorRemapT`).
   - **Post:** the bloom chain (`vebloombrightpass → downsample → downsample2 → horizontal/vertical`), `vepostprocess`,
     `veposteffectfb`, `vefog`, `veambient`, `vepostdeferred`, `veselfillum`.
   - **The game has no SSAO, no TAA and no tonemapper beyond the grading LUT.**
4. **ReXGlue removed Xenia's FSR and CAS.** Xenia added FidelityFX FSR (EASU+RCAS), CAS and FXAA to its presenter in the
   January 2022 presentation update. ReXGlue's presenter has only `kBilinear` and `kBilinearDither` (`host/presenter.h:228`).
   FXAA survives only as `gpu.xenos.swap_post_effect=fxaa|fxaa_extreme`, which is applied on the guest-output side.
5. **2x on ROV holds 60 fps once the pipelines exist.** In `scale2-rov` the frame stats sit at 59-61 fps with `frame_ms` 16.66.
   The 33-38 fps stretches at the start of every log, including 1x, line up with the intro FMVs: the `NtCancelIoFile` stub fires as each video ends.
   3x has not been measured.

---

## TRACK 1: kill the compile stalls and pop-in

### How ReXGlue compiles today (D3D12)
- **Analysis** (ucode parse) runs on the command-processor thread at first use.
- **Translation** to DXBC (SM 5.1, `dxbc_switch` on) and **driver PSO creation** run on background threads
  when `gpu.xenos.async_shader_compilation=true` (the default).
- A draw whose pipeline isn't ready is **skipped**. That is the pop-in.
- **The exception is depth-only draws** (`pixel_shader == nullptr`), which always compile synchronously (`pipeline_cache.cpp:846`).
  So shadow-map passes can still cause hitches.
- Queue order: `pipeline_priority.h` sorts RT0 writers first, then other visible RTs, then depth-only.
- **At title attach**, `InitializeShaderStorage` translates the stored shaders in parallel, then creates **every** stored pipeline
  before the guest's first draw. That is the black screen with the GPU busy (56 s cold at 2x ROV).
- **DXIL is not used for rendering.** DXC and `IDxbcConverter` are loaded only for disassembly (`dxbc_disasm_dxilconv`).
- **There is no `ID3D12PipelineLibrary`.** Warm starts rely on the NVIDIA driver's disk cache, keyed on DXBC bytes plus state.
- **`gpu.xenos.dump_shaders=<dir>` exists.** It writes `shader_<hash>.ucode.bin.*`, the disassembly and the translations.
  It is useful for mod authors on their own machine, and the output must never be shipped.

### Options evaluated

| # | Idea | Expected gain | Effort | Risk | Depends on |
|-|-|-|-|-|-|
| 1.1 | **Ship the pipeline list and precompile behind "Optimising shaders"** (already designed in installer.md §10) | Removes pop-in for every recorded pipeline. The stall becomes a one-off progress screen | as designed (about 1-2 w) | low | playthrough coverage; installer |
| 1.2 | **Measure a cold RTV compile.** Hypothesis: RTV pixel shaders are far smaller (fixed-function blend, no EDRAM emulation), so they compile much faster than ROV's ~1.9 s each | If confirmed, shipping RTV plus the #1131 bias backport (graphics.md) shortens the first-run screen severalfold *and* makes frames cheaper | 1 test run | none | Dan's PC, the game closed |
| 1.3 | **Move resolution scale from DXBC literals into the system constant buffer** (keep a 1x fast path where cheap) | Changing scale no longer recompiles anything: same DXBC, warm driver cache. Also needed for any in-game scale slider | 3-5 d SDK patch | medium (EDRAM addressing in the ROV OM; the texture-offset maths) | SDK edit freeze; upstream to rexglue-sdk |
| 1.4 | **Async with a timeout**: let a draw wait up to ~4-8 ms for its pipeline before skipping it. Also make depth-only pipelines async with the same timeout | Most late pipelines finish inside the budget, so you see a small hitch rather than a missing object. Shadow passes stop hitching | 1-2 d SDK patch | low | none |
| 1.5 | **Progressive startup and per-map tags** (installer.md §10.4) | Cold first launch drops from about a minute to seconds | 1 w | medium | 1.1, SDK progress hooks |
| 1.6 | `ID3D12PipelineLibrary` in `shaders/local/` | Survives NVIDIA cache eviction or driver wipes (but not driver updates). Helps AMD and Intel more | 2-3 d | low | none; nice-to-have |
| 1.7 | More compile threads | **None.** There are already 28. The bottleneck is per-pipeline driver time | — | — | skip |
| 1.8 | DXIL via DXC, or DXBC→DXIL through dxilconv | **Unknown, probably none.** The driver back-end dominates, and NVIDIA compiles DXBC natively. It would also add DXIL validation and signing work. Xenia has never done it | 1-2 w | medium | skip unless a profile shows the driver front-end is the cost |
| 1.9 | **Ubershader** (a GPU interpreter for Xenos microcode) | No stall and no pop-in even for unrecorded pipelines | **6-10 w** for an expert | **high** | see below; not recommended |

**Ubershader read (1.9).**
- Dolphin's ubershaders interpret a *fixed-function* configuration (TEV and blend state), which is small and finite.
- Xenos shaders are real programs. An interpreter would have to run, per vertex and per pixel:
  - the control-flow program (exec, loop, call and jump, with predication, `aL` and `a0` addressing)
  - co-issued vector and scalar ALU ops over 128 dynamically indexed temporaries
  - vertex fetch from shared memory, which ReXGlue already does with raw buffer loads
  - texture fetch through fetch constants (needs bindless; the 4070S has it), kill, and memexport
- On the ROV path the interpreter would also have to sit in front of the in-shader output merger.
- **Precedent:** RPCS3 shipped exactly this for RSX in 2020 (PR #8106, "Async with Shader Interpreter"). It began without
  flow control, ran slowly while interpreting, and it is now their default.
- **Xenia has never had one.** There is nothing in ReXGlue's source, and I found no upstream work on it.
- **For this port it isn't worth it.** Eat Lead has a **closed, enumerable** shader set: 576 shaders and about 800-3000 pipelines per path,
  most of them in the `.rcfg` and 15 map files. Full playthrough coverage plus 1.1, 1.4 and 1.5 gets the same player-visible
  result for a fraction of the work. Revisit only if ReXGlue upstream wants it for every title.

**Shipped-list caveat for the installer worker:** because of finding 2, one shipped `.xpso` per render path covers every scale.
`shaders.state` should still record the scale, since a scale change means a cold driver compile until 1.3 lands.

### Pipeline precompile: runtime interface (SDK branch `eatlead/pipeline-precompile`, for matt-hazard-installer)
This is the runtime half of installer.md §10, covering items 1.1 and 1.4 above. The installer owns everything before launch:
- the shipped list and recipes
- rebuilding the `.xsh` and merging the shipped `.xpso` into the player's cache
- `shaders.state` and the decision "this launch is probably cold"
- the screen's look

The SDK owns creating the pipelines, reporting progress, and holding the game until they're done.

**What changes in the SDK (D3D12, the shipping path):**
- **The stored pipeline list is created in the background.** Today the command-processor thread creates every stored pipeline before the first guest
  draw, which is the "black screen with the GPU busy". Now:
  - Shaders are still translated up front (tens of ms).
  - The stored pipelines go to the creation worker threads, and the command processor carries on.
  - Stored pipelines queue at their normal priority. When a guest draw needs one that hasn't started, it's moved to the front of the queue.
- **A draw whose pipeline is still being created waits a short while** (`gpu.xenos.async_pipeline_wait_ms`, default 10 ms) before it is skipped.
  That turns most pop-in into a hitch of at most that length. 0 restores the old behaviour (skip at once).
  - Depth-only pipelines (no pixel shader) stay synchronous, as today: skipping a depth pre-pass could break later passes that test against it.
- **Optional title hold.** With `gpu.xenos.precompile_hold_title=true`, the title's main thread isn't started until every stored pipeline has been created,
  or the player skips, or a safety timeout passes (`gpu.xenos.precompile_hold_timeout_s`, default 600, 0 = none).
  - The window, the present thread and the overlays keep running, so the "Optimising shaders" screen draws normally.
  - No game logic, audio or FMV runs behind it.
  - The port sets this to `true` in its built-in defaults.
- **Vulkan:** gets the same progress reporting and title hold. Its stored pipelines are still created on the command-processor thread, as before,
  because its async path draws with placeholder pipelines rather than skipping. The Windows build uses D3D12.

**API** (public, `include/rex/gpu/graphics_system.h`; `IGraphicsSystem` goes from version 4 to 5):
```cpp
struct PipelinePrecompileProgress {
  enum class Phase : u8 {
    kNotStarted,   // no title attached yet, no Xenos driver, or gpu.xenos.store_shaders is off
    kTranslating,  // reading the .xsh and translating its shaders (tens of ms)
    kCreating,     // creating the pipelines of the stored .xpso list
    kDone,         // every stored pipeline has been created or has failed
  };
  Phase phase = Phase::kNotStarted;
  u32 pipelines_total = 0;   // stored pipelines to create; known once kCreating starts
  u32 pipelines_done = 0;    // created or failed, 0..pipelines_total
  u32 pipelines_failed = 0;  // creation failures (driver errors), included in pipelines_done;
                             // draws using them are skipped, as before
  f64 elapsed_ms = 0.0;      // since kTranslating started; stops at kDone
  bool title_held = false;   // the title's main thread is waiting for kDone or ReleaseTitleHold
};

// Snapshot, any thread, cheap (atomics). The intended use: poll it once per frame from the overlay.
virtual PipelinePrecompileProgress GetPipelinePrecompileProgress() const = 0;

// Calls fn on every phase change, and at most every 50 ms while creating. It runs on a GPU worker
// thread: copy the value and return, never block or touch the UI from it. The ScopeGuard
// unregisters it.
virtual ScopeGuard OnPipelinePrecompileProgress(
    MoveOnlyFunction<void(const PipelinePrecompileProgress&)> fn) = 0;

// The screen's Skip button: start the title now. Creation goes on in the background, and draws
// whose pipeline isn't ready use the wait-then-skip rule above. Safe to call at any time, any thread.
virtual void ReleaseTitleHold() = 0;
```

**Settings** (`gpu.xenos`, all runtime-safe unless noted):

| Setting | Default (SDK) | Port default | Meaning |
|-|-|-|-|
| `precompile_hold_title` | `false` | `true` | Hold the title until the stored pipelines exist (requires restart; read at title launch) |
| `precompile_hold_timeout_s` | `600` | `600` | Give up holding after this long (0 = never) |
| `async_pipeline_wait_ms` | `10` | `10` | How long a draw waits for its pipeline before being skipped (0 = skip at once) |

**How the installer screen uses it** (installer.md §10.3; the port's settings overlay draws it):
1. At title launch, if `shaders.state` says the cache is probably cold, or as soon as `elapsed_ms` passes 500 ms while not `kDone` (the time-based safety net),
   show "Optimising shaders for your graphics card". Otherwise show nothing: a warm cache finishes in under a second.
2. Each frame: `p = GetPipelinePrecompileProgress()`.
   - Show `p.pipelines_done / p.pipelines_total`.
   - Estimate the remaining time as `elapsed_ms / pipelines_done * (total - done)`, once `done` is at least 20.
   - Show the reason text from `shaders.state`.
3. **Skip** button → `ReleaseTitleHold()`. Hide the screen when `p.phase == kDone` or `!p.title_held`.
   - The phase can read `kNotStarted` for up to about 1 s while `title_held` is already true: the GPU thread is still starting.
     Show "Preparing…" with no bar for that.
   - `ReleaseTitleHold()` does nothing before the title is held, so offer Skip only while `title_held` is true.
4. After `kDone`, write the new `shaders.state` (driver version, render path, scale, list hash) so the next launch is known to be warm.
   - `pipelines_failed > 0` is worth a log line, but not a dialog. Those pipelines failed in the driver, and their draws are skipped,
     exactly as when the same failure happens in play.

**Guarantees and limits:**
- `pipelines_total` counts only pipelines from the stored list. Ones discovered during play are not counted, so the bar never runs backwards.
- With `store_shaders=false` or no cache root, the phase stays `kNotStarted` and the title isn't held.
- On a warm driver cache the whole thing takes 0.3-1 s on RTV (depthbias.md), so the screen should rarely appear after the first launch.

**Status (2026-12-07):** implemented on the fork's `eatlead/pipeline-precompile` (`347fb9b`, review fixes noted in `01b1ecd`), reviewed,
fixed and re-reviewed. Pushed to the fork.
- Linux, Vulkan on lavapipe: held, then 51/51 created, then the title started. No hold without the setting or without shader storage.
  Skip started the title 24 ms after the hold while creation finished in the background.
- The tracker has unit tests (hold, skip, timeout, stop, concurrent counting), checked by mutation.
- **Windows D3D12 (Dan's PC, RTX 4070 SUPER, 21 creation threads, under the PC lock, game quit itself after 20 s at the menu):**

  | Run | Pipelines | Creation | Title held | First frame stats | Menu fps min/median | Errors |
  |-|-|-|-|-|-|-|
  | rtv2x-hold (1st) | 3613/3613, 0 failed | 370 ms | 594 ms | +2.1 s | 30 / 36 | none |
  | rtv2x-hold (2nd) | 3613/3613, 0 failed | ~230 ms | 230 ms | +1.7 s | 31 / 36 | none |
  | rtv3x-hold "cold" | 3613/3613, 0 failed | 1152 ms | 1338 ms | +2.7 s | 32 / 36 | none |
  | rtv2x-nohold | 3613/3613, 0 failed | 880 ms (in background) | no hold | +1.4 s | 30 / 36 | none |
  | rtv4x-nohold "cold" | 3613/3613, 0 failed | 1153 ms (in background) | no hold | +1.4 s | 31 / 36 | none |

  - Progress reached the subscriber from the creation threads in about 50 ms steps, phases 0, 1, 2, 3 in order, and `held` went false
    exactly once, when phase 3 arrived.
  - **"Cold" wasn't really cold.** A fresh cache root at 3x/4x took about 1.15 s against 0.37 s warm: NVIDIA's own driver shader cache
    still held most of the compiled code. A first install on a clean driver cache will be slower. Measuring it would mean clearing the
    driver cache, which is a system change I didn't make; the installer's first run on a clean machine is the real test.
  - **Without the hold** the title starts at once and reaches the menu sooner (+1.4 s against +1.7 to +2.7 s), with creation finishing
    in the background. Menu fps is the same either way. With a warm driver cache the hold costs under 1.5 s, so it only matters on a
    first run, which is when the installer's screen shows it.
- **Port side:** once the branch is merged into `eatlead/main` and the submodule pin moves, add `gpu.xenos.precompile_hold_title=true`
  to `kTitleSettingDefaults` in `port/src/main.cpp`, and the screen to the settings overlay.

---

## TRACK 2: modern visual techniques

### T2.1 Present-time post-processing (cheap, no game knowledge)

| Idea | Gain | Effort | Risk | Notes |
|-|-|-|-|-|
| **Backport Xenia's FSR1 (EASU+RCAS) and CAS presenter effects** | CAS gives visible sharpness at 1x and 2x for about 0.1 ms. EASU upscales the 1x/2x output to 4K better than bilinear | 2-4 d (self-contained: the presenter, the FidelityFX headers (MIT) and settings for both D3D12 and Vulkan) | low | The code exists upstream (Xenia, 2022). Expose it as `gpu.present_effect=bilinear\|cas\|fsr` plus a sharpness setting |
| **SMAA 1x** at present (replacing `swap_post_effect` FXAA) | Better than FXAA on edges and less blur on HUD text. Mostly useful at 1x, for weak GPUs or Steam Deck-class hardware | 3-5 d (the SMAA reference shaders, MIT; area and search LUTs) | low | Redundant at 2x+ SSAA. Runs on the final image, HUD included. Low priority |
| Driver features: **RTX HDR, RTX Dynamic Vibrance, Windows 11 Auto HDR** | HDR output with zero dev work (see T2.6) | 0 | none | Just document them for players |

### T2.2 Temporal AA / DLSS / FSR2+ / XeSS: honest feasibility
**What exists:**
- Depth is available. The game writes linear-ish depth into `veDeferredBuffer4` and resolves it to a texture, and the host also has the EDRAM depth.
- Camera matrices are available without reverse engineering. The deferred light passes upload `veCameraToWorld` and
  `veViewportToCamera`, and the CTAB gives their float-constant registers. The port can capture them each frame when it sees
  a light-pass shader hash.
- So **camera-only motion vectors** (reprojecting depth with the previous view-projection) are realistic for static geometry.

**What breaks it:**
- **Moving objects:** characters, ragdolls, muzzle flashes and particles have no motion vectors. Per-object motion vectors would need
  every skinned draw rendered twice with the previous frame's bones (`veBoneArray`), which in an emulated renderer is a deep project.
  Without them, DLSS or FSR2 ghost or smear on characters, the main thing on screen in a third-person shooter.
- **Where to insert it:** a temporal pass has to run on the lit HDR scene *before* bloom, the colour remap and the HUD. That means detecting
  the `vedownsampleoutput` draw and running a host compute pass on its source texture mid-frame, inside the EDRAM/resolve machinery.
  It's doable (the resolve of `veHDRTexture` is a natural hook), but it's new SDK plumbing.
- **Upscaling (render low, output high) doesn't fit at all.** ReXGlue applies one draw-resolution scale to every render target,
  so the post passes after the hook would run at the low resolution anyway. Only **DLAA, or TAA at native scale** (anti-aliasing, not upscaling) is coherent.
- **Jitter** needs a hook on the projection matrix (`veLocalToProjection`) or a host-side viewport offset per frame. The latter is easy, since the
  SDK owns the viewport.

**Verdict:** DLAA or TAA at native scale with camera-only motion vectors: **4-6 weeks, high risk**, ghosting on characters, and it needs
the shader-identification layer (T2.4) first. Gain over 2x/3x SSAA, which the 4070S already runs, is **small**.
DLSS/FSR2 as an *upscaler*: **not realistic** in this architecture. **Recommendation: don't do it.** Spend the effort on 2x/3x SSAA plus CAS,
and on the RTV path for headroom.

### T2.3 Shader replacement framework (the enabler for T2.4-T2.6)
How Dolphin graphics mods and RPCS3 community patches work, adapted to ReXGlue:
- **Identity:** ReXGlue already keys shaders by `XXH3_64(ucode)` (`Shader::GetUcodeDataHash`). That is stable across runs and is what the
  `.xsh` and `dump_shaders` use.
- **Naming (new, cheap):** a local tool `tools/scripts/shader_names.py` matches each cached ucode hash against the player's own `.rcfg`
  and map files and reads the adjacent CTAB technique and uniform names.
  - A prototype run in this session named the Linux front-end cache's pixel shaders, for example `710377190FDB53DD` = `vepostdeferred`,
    `41EA98EEA7A0D2CF` = a `vespotlight*vsm` light, and `D0A4A4DDE2B605EB` = `vesunlightshadow`.
  - Vertex shaders don't match byte-for-byte (fetch patching, see installer.md) and need the recipe-style fuzzy match.
  - Output: a hash → name and uniform-register table. It is local only: it's derived from the disc, so never commit it, and never ship dumps.
- **Replacement files:** `mods/shaders/<hash>.ps.hlsl` (or `.vs.hlsl`), plus an optional `<hash>.toml`
  (enable flag, extra host textures to bind, user parameters exposed in the settings overlay).
- **Hook:** in `PipelineCache::TranslateAnalyzedShader`, if a replacement exists for the hash, compile it with **FXC (`d3dcompiler_47`, SM 5.1)**
  to DXBC and use those bytes instead of the translator's output.
  - The translation, the bindings and the root signature stay the translator's, so the texture cache, constants and storage still work unchanged.
  - Compile failures fall back to the original and log a message.
  - Mods are part of the pipeline key, so they work with the `.xpso` lists. The **mod hash must be part of the driver-cache invalidation** in `shaders.state`.
- **Authoring interface:** a header `xenos_replace.hlsli` that the port generates *per hash* (a "template" dump). It contains:
  - the exact system-constant and float-constant cbuffer layouts ReXGlue binds
  - the interpolator struct, in the translator's order
  - `XeTex2D(fetch_slot, uv)`, wrapping bindless lookup through the shader's texture-binding table
  - `XeOutput(color[4], depth)`, which emits the translator's **RT-format epilogue** (gamma-as-unorm16, 7e3/float16 handling,
    alpha test) for that pipeline
- **The ROV path is the hard part.** There, the output merger is translator-generated DXBC inside the pixel shader (EDRAM UAV with interlock),
  and an HLSL author can't reasonably reproduce it.
  - **Support replacement on the RTV path only.** That's one more reason to land the #1131 depth-bias backport and ship RTV.
  - Hybrid option: compile the replacement as a DXBC *function* and splice in the translator's OM. That is more work; defer it.
- **Effort:** 2-3 weeks (hook, template generator, FXC plumbing, naming tool, overlay toggles). **Risk:** medium.
  Constant and interpolator layout drift across SDK versions breaks mods, so version the header.
- **Dependencies:** the SDK edit freeze lifted; the RTV path (#1131).

### T2.4 What replacements are worth writing (once T2.3 exists)

| Target shader(s) | Change | Gain | Effort | Risk |
|-|-|-|-|-|
| `veambient` (reads normal B2, B3, depth B4) | **SSAO, GTAO-lite.** A host compute pass builds a half-res AO texture from Buffer4 depth and Buffer2 normals before the ambient draw. The replacement `veambient` multiplies ambient by it. The camera parameters come from `veViewportToCamera` | **High.** The game has no AO, and its flat ambient is its most dated look | 1-2 w (needs the "extra host texture" hook and a pass inserted before a given shader hash) | medium (halos at depth discontinuities; the G-buffer depth encoding has to be confirmed from a dump) |
| `vesunlighthiresshadow` / `loresshadow` (CSM) | Better filtering: more-tap Poisson/PCF across cascade fades, blending between cascades, a normal-offset bias. Resolution comes free from host scale | medium-high (soft, stable sun shadows) | 3-5 d per shader family | low-medium (acne; tune the bias) |
| `*vsm` light variants | Stronger light-bleed reduction (linstep on `veLightBleedBias`) or an EVSM-style warp in the lookup. Full EVSM needs a different moment format, which is guest-controlled, so skip that | medium (removes VSM light bleeding through objects) | 2-4 d | low |
| `*vsm` light variants: **hard self-shadow line** (seen 2026-12-07) | See "Backlog: VSM self-shadow line" below. Soften the self-shadow terminator: a min-variance floor and a wider `veVarianceBias` lerp, or a few PCF-style taps of the moments in the replacement light shader | medium (a visible artefact on props) | 2-3 d, after T2.3 | low-medium (must not reintroduce bleeding) |
| `vedownsampleoutput` / `vecolorremap_runtime` | An optional modern tonemap (an AgX or ACES fit) *before* the game's grading LUT, plus an exposure setting | medium; a matter of taste | 2-3 d | medium (changes the art direction, so make it opt-in) |
| bloom chain | Replace the brightpass and downsample with a 13-tap firefly-resistant downsample (Jimenez 2014), keeping the same targets | fixes shimmer and fireflies at 2x/3x | 3-5 d | low-medium (also see the #1107 threshold in graphics.md) |

#### Backlog: VSM self-shadow line on props (found in the depth-bias A/B, 2026-12-07)
- **What:** a hard, straight light/dark split across flat faces of props, such as the red TOFU tub lids in the level 1 warehouse
  (`notes/screens/rtvfix-2x-shadows.png`, local only). It looks like the object shadowing itself with no penumbra.
- **Ruled out:** present in `rov-1x`, `rov-2x` and `rtvfix-2x` (depthbias.md). So it's not the depth-bias fix, not the 2x scale, and not RTV vs ROV.
- **Two candidates left:**
  1. **The original game's look.** VSM gives sharp terminators when a receiver is nearly coplanar with its own occluder and the variance there is
     tiny. `veVarianceBias` and `veLightBleedBias` are tuned per light, so this may simply be how it looked on a 360.
  2. **An inaccuracy shared by both Xenia render paths.** For example, the moment render target's format or precision on the host
     (`k_16_16_FLOAT`, `k_2_10_10_10_FLOAT` or `k_32_32_FLOAT` mapping; both paths share the texture cache and resolve conversion), or how the VSM
     blur pass samples (filtering of a float format, half-texel offsets).
- **How to tell which:**
  - Compare against real-hardware footage of the same spot: a YouTube longplay of level 1 (the warehouse TOFU shelf) at 720p, or a capture card if Dan has one.
    No Xenia compatibility report exists for 445007EB, and I found no shadow-specific report.
  - If the real hardware is soft, capture the shadow pass with PIX or RenderDoc on RTV. Check the format of the moment render target, the blur pass's
    sampler (point vs linear) and the moment values around the terminator, and compare them with what `vespotlightvsm`/`vesunlight*` expect.
- **Fix route if it's the game's look:** the `*vsm` row in the table above (a shader replacement softening the terminator). If it's an emulation inaccuracy:
  fix it in the SDK (format mapping or sampler), which then benefits every title.

### T2.5 Performance on the 4070S at 2x and 3x with ROV
- **Measured:** 2x ROV holds 60 fps in what Dan played (`scale2-rov` log). **Not measured:** 3x, a heavy firefight, or GPU time per frame.
- **Where the time goes (expected, needs a capture to confirm):**
  - ROV pixel shaders do the blending and depth in-shader under an interlock. Overdraw from **additive deferred light volumes**
    (one draw per light, each reading the 5-target G-buffer) and **particles** serialises on the ROV interlock. The cost scales with scale², so 3x is 2.25× the pixels of 2x.
  - Every render target is scaled, including **shadow maps and their VSM blur passes**, and the half- and quarter-res bloom buffers.
    At 3x a 1024² shadow map becomes 3072², with the blur at the same size.
  - Resolves and EDRAM ownership transfers also grow with scale².
- **Cheap wins, in order:**
  1. **RTV path plus the #1131 bias backport.** Fixed-function blend and depth instead of interlocked pixel shaders. Typically the largest
     single GPU saving in Xenia at high scales, and it also speeds up the cold compile (1.2). 1-2 d, already planned in graphics.md.
  2. **`draw_resolution_scale_threshold` (canary #1107)** keeps small post buffers unscaled. It saves fill time and fixes the bloom offset. 2-3 d.
  3. Optional **per-target scale caps**, for example capping shadow maps at 2x when the main view is 3x. 2-3 d, low risk, and exposed as a "shadow quality" setting.
  4. Keep `readback_resolve=none` and `readback_memexport_fast` (already the defaults).
- **How to measure (Dan's PC, when free):** frame stats at {1x, 2x, 3x} × {rov, rtv} in the level 1 warehouse and a firefight,
  plus one **PIX timing capture** at 3x ROV to rank draws by GPU time. ReXGlue is built with Tracy (`REXGLUE_ENABLE_TRACY=ON`) for the CPU side.

### T2.6 HDR output
- **Now, for free:** NVIDIA RTX HDR (NVIDIA app) or Windows 11 Auto HDR on the D3D12 swap chain. Document both in the README or FAQ.
- **True HDR, later:** the game already lights in float16 (`veclearfloat16`, `veHDRTexture`). A native HDR path would need:
  1. a replacement `vedownsampleoutput` or colour-remap shader that writes scene-referred values
  2. an SDK override forcing the guest **backbuffer render target and its resolve to a float16 format**. It's 8888 in EDRAM today.
  3. an scRGB swap chain in the presenter, plus paper-white scaling for the SDR HUD that is drawn afterwards

  That's 2-4 weeks with high risk: format overrides ripple through EDRAM and the texture cache. **Do it only after everything above.**

---

## Recommended order
| # | Item | Track | Effort | Why now |
|-|-|-|-|-|
| 1 | Cold-compile test: RTV vs ROV, 1x and 2x (1.2), plus 3x frame stats and a PIX capture (T2.5) | 1+2 | 1 session on Dan's PC | Cheap, and it decides whether RTV becomes the shipping path, which drives most of what follows |
| 2 | #1131 depth-bias backport, then switch the default to RTV (graphics.md) | 1+2 | 1-2 d | Faster frames, faster cold compile, and it unlocks shader replacement |
| 3 | Shipped pipeline list and the "Optimising shaders" screen (installer.md §10) | 1 | ~1-2 w | Removes first-play pop-in for players |
| 4 | Async with timeout, and async depth-only pipelines (1.4) | 1 | 1-2 d | Covers whatever the list misses |
| 5 | Backport the FSR1/CAS presenter effects (T2.1) | 2 | 2-4 d | Visible gain, low risk, self-contained |
| 6 | Scale into constants (1.3) | 1 | 3-5 d | Makes the resolution option change instantly; upstreamable |
| 7 | Shader naming tool, then the replacement framework on RTV (T2.3) | 2 | 2-3 w | The enabler for everything modern |
| 8 | SSAO via `veambient`, then CSM filtering and VSM bleed fixes, then bloom (T2.4) | 2 | 1-2 w each | The biggest "doesn't look 2009" wins |
| 9 | #1107 threshold and per-target scale caps (T2.5) | 2 | ~1 w | Perf headroom for 3x |
| 10 | Progressive startup and per-map tags (1.5) | 1 | 1 w | Polish for slow PCs |
| later | Optional tonemap, true HDR output, SMAA for low-end | 2 | 2-4 w | Taste or high risk |
| skip | Ubershader, DXIL, more threads, DLSS/FSR2 upscaling, TAA/DLAA | — | — | Poor cost-to-gain or no fit (reasons above) |

## Constraints respected
- No edits to `port/src` or the SDK. No builds. Nothing ran on Dan's PC. No commits.
- No shader bytes are in this file. The hash → name prototype ran in the session scratchpad on local files only. Its output is game-derived
  and must stay local, like the `.xsh`.

## Sources
- Xenia presentation update (FSR/CAS/FXAA), Jan 2022: https://xenia.jp/updates/2022/01/29/presenting-the-presentation-update-amd-fidelityfx-fsr-fxaa-cas-vrr.html
- RPCS3 shader interpreter (async plus interpreter), PR #8106: https://github.com/RPCS3/rpcs3/pull/8106
- Dolphin ubershaders background: https://www.pcgamer.com/au/the-dolphin-emulator-developers-spent-two-years-fixing-a-nearly-impossible-to-solve-stuttering-problem/
- xenia-canary #1131, #1107: see graphics.md
