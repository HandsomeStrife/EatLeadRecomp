# FSR 1 / CAS presenter effects: SDK backport (2026-12-07)

Item 5 of shaders.md: AMD FidelityFX Super Resolution 1 (EASU + RCAS) and Contrast Adaptive Sharpening as presenter effects.
Xenia has had them since its 2022 presentation update; ReXGlue's presenter had only bilinear and bilinear+dither.

## What was done
- **SDK branch** `eatlead/presenter-fsr-cas`, commit `e8cc62c`, on v0.13.1, pushed to the fork. Worktree `/srv/apps/matt-hazard-wt/sdk-presenter`.
  - It's not stacked on `eatlead/main` yet. Stack it once it has passed the Windows test.
- **Source:** a port of Xenia `95a5c3e` (`presenter.cc`, `d3d12_presenter.cc`, `vulkan_presenter.cc`) into ReXGlue's restyled presenter.
  - The paint flow is now a chain of up to 6 effects with intermediate images: D3D12 textures with RTV/SRV, Vulkan images with their own render pass.
  - Intermediate and final (swapchain) pipelines are separate.
- **Settings** (`gpu.xenos.*`). The paint config is rebuilt from them on every paint, so a settings menu can change them live with no restart.
  (Before this, ReXGlue built it once at startup, so even `present_dither` needed a restart.)

| Setting | Values | Default | Meaning |
|-|-|-|-|
| `present_effect` | `bilinear`, `cas`, `fsr` | `bilinear` | `fsr`: EASU passes + RCAS when upscaling, CAS otherwise. `cas`: sharpen 1:1 or resample by up to 2x2, then bilinear |
| `present_cas_sharpness` | 0.0 - 1.0 | 0.0 | Extra CAS sharpness |
| `present_fsr_sharpness_reduction` | 0.0 - 2.0 stops | 0.2 | RCAS: 0 is the sharpest |
| `present_fsr_max_upsampling_passes` | 1 - 4 | 4 | Each EASU pass upscales by up to 2x2. Bilinear stretches the rest |
| `present_dither` (existing) | bool | false | Applied to the final effect only |

- **When each effect actually runs.** The guest frame is 1280x720, multiplied by `gpu.resolution_scale`. FSR only engages when that is smaller
  than the window:
  - At the shipping 2x on a 1080p screen (2560x1440 into 1920x1080), `fsr` falls back to CAS downsampling.
  - At 1x on 1080p it's one EASU pass + RCAS. At 1x to 4K it's two EASU passes + RCAS.
  - So for Dan's 2x default, `cas` and `fsr` behave the same: a sharpened downsample.
- **Upstream bug fixed on the way:** Xenia sizes the D3D12 intermediate RTV range by `kGuestOutputMailboxSize - 1` (2). With more than two intermediates
  (over 4x upscaling, such as 720p to 8K, or the passes limit plus bilinear) it writes past the RTV heap. Sized here by `kMaxGuestOutputPaintEffects - 1`.
  Worth reporting to Xenia.
- **Shaders:**
  - Xenia's committed bytecode for its `guest_output_ffx_*.xesl` shaders, built from FidelityFX CAS `9fabcc9` and FSR `a21ffb8`.
  - The DXBC is byte-identical to Xenia's. The SPIR-V has its debug instructions stripped.
  - That is exactly how ReXGlue's five existing presenter shaders relate to Xenia's, checked for all five. The only difference is one `OpUndef`
    ID number, which is semantically identical.
  - The 14 new headers were then compared word for word against Xenia's.
- **Licences:** FidelityFX CAS (© 2020 AMD) and FSR 1 (© 2021 AMD) are both MIT. The compiled shaders are derived from them, so:
  - their licence texts are in `docs/licenses/FidelityFX-CAS/LICENSE.txt` and `docs/licenses/FidelityFX-FSR/license.txt`
  - they install to `licenses/FidelityFX-CAS|FSR`
  - they are listed in `docs/site/pages/appendix/third-party.md`
  - each header carries the copyright and licence pointer

  Xenia's code is BSD-3, as the rest of the SDK. The game's own NOTICES (installer.md) must list FidelityFX CAS and FSR too.

## Verified on Linux
- The SDK builds and installs with `-Werror` (Linux Vulkan module).
- The D3D12 presenter passes a syntax-only Windows compile against DirectX-Headers. Every error it reports is a known mingw ABI quirk that the
  untouched file shows too, and a planted error is caught.
- **The Vulkan presenter runs** with the port on lavapipe (Mesa software Vulkan) under Xvfb. Screenshots stay in the session scratchpad (game content):

| Window | Effect | Path exercised | Result |
|-|-|-|-|
| 1920x1080 | `bilinear` | 1 pass | baseline |
| 1920x1080 | `cas` | CAS resample 720p to 1080p | same image (mean difference about 1 grey level), sharper: edge energy +4 % (legal screen), +20 % (logo) |
| 1920x1080 | `fsr` | EASU + RCAS (1 intermediate) | same image, sharper: +11 % (legal screen). Text visibly crisper at 1:1, no ringing or offset |
| 3840x2160 | `fsr` | 2 EASU passes + RCAS (2 intermediates) | correct, full-screen |
| 3840x2160 | `fsr`, `max_upsampling_passes=1` | EASU + RCAS + bilinear | correct, full-screen |
| 1280x720 | `fsr` + dither | CAS sharpen 1:1 + dither (FSR falls back) | correct |
| 3840x2160 | `bilinear` | 1 pass | baseline |

- An independent review against upstream found no defects in the flow or either paint loop. Its three findings are fixed and re-reviewed:
  the settings weren't live; a failed Vulkan intermediate framebuffer left its image in use; and the Vulkan expand workaround's condition was too broad.
  After the fixes, the FSR output matches the earlier run.
- No presenter errors or validation failures in any log. The only `E` line, "indirect buffer failed to execute a packet", appears in the bilinear
  baseline too, at the moment `timeout` stops the game.
- Not covered: the Khronos validation layer isn't installed here, and lavapipe is lenient.

## Windows test (plan; results below)
1. **Build.** Same procedure as depthbias.md, in its own folders, e.g. `D:\matt-hazard\wt-sdk-presenter`. Its version must come from git, as with the
   depth-bias copy, or build it from the stacked `eatlead/main` once merged. Install, remove its registry entry, then build the port against it
   with `-DCMAKE_PREFIX_PATH=<prefix> -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF`.
   With the submodule branch (`feature/sdk-submodule`) this becomes `scripts\build-sdk.ps1` once the pin includes the presenter commit.
2. **Runs.** Same spot in level 1 (the TOFU shelf, then the HUD in a firefight). Set the window or screen per row:

| Run | Args | Look for |
|-|-|-|
| P1 | `--gpu.resolution_scale_x=1 --gpu.resolution_scale_y=1 --gpu.xenos.present_effect=bilinear` (1080p) | baseline: soft 720p upscale |
| P2 | same, `present_effect=fsr` | one EASU + RCAS: sharper edges and text, no halos |
| P3 | same, `present_effect=cas --gpu.xenos.present_cas_sharpness=0.5` | sharper than P1, a little softer on edges than P2 |
| P4 | shipping 2x defaults, `present_effect=fsr` | CAS downsample: slightly crisper than 2x bilinear |
| P5 | P2 at 4K output (DSR/DLDSR 2.25x, or a 4K display) | two EASU passes: no corruption, no black screen |
| P6 | P2 with `--gpu.d3d12.debug=true` (needs Graphics Tools) | no D3D12 validation errors: barriers and RTV/SRV indices |

   Also change `present_effect` live in the settings menu or console. It should switch on the next frame, with no restart and no flicker.
   Record fps against P1 (the effects cost under 0.2 ms at 1080p on a 4070S).
3. **Pass:** P2-P5 look right with no D3D12 errors, and fps is unchanged within noise. Then stack the commit on `eatlead/main`, move the submodule pin,
   and add the four settings to the PC settings menu (plus `present_dither`).

## Windows test: result (2026-12-08, Dan's PC): **pass**
- **Build:** `D:\matt-hazard\wt-sdk-presenter` = fork `eatlead/main` (65a50da) + cherry-pick of `e8cc62c` (clean), describe `v0.13.1-2-ga3dd47c`,
  registry entry removed. The commit changes no public headers, so `D:\matt-hazard\wt-fsr` is the autoplay test exe (`wt-d4`) with its 20 SDK
  DLLs swapped; every log confirms `SDK build 0.13.1.2-dev.ga3dd47c`.
- **Runs:** autoplay route (continue, level 1 alley, walk to the biohazard crates, 20 s fps window between markers, quit), fullscreen 1920x1080
  (RTX 4070S, 60 Hz). Captures are `PrintWindow` after the presenter (the harness screenshot is pre-presenter), kept in the session scratchpad
  (game content). One run per variant, each under the PC lock, all exited 0.

| Run | Effect | Laplacian variance alley / crates | Look | fps window |
|-|-|-|-|-|
| P1 | 1x `bilinear` | 95 / 99 | soft 720p upscale | 59.8 |
| P2 | 1x `fsr` | 230 / 376 | clearly sharper (mesh fence, shutter, crate edges), no halos, ringing, offset or corruption | 59.8 |
| P3 | 1x `cas`, sharpness 0.5 | 88 / 145 | between P1 and P2 | 59.9 |
| P4 | 2x `bilinear` | 296 / 257 | baseline for 2x | 59.9 |
| P4 | 2x `fsr` (CAS downsample) | 289 / 361 | crates crisper, alley the same (frame content differs between runs) | 60.0 |
| P6 | 1x `bilinear` + `gpu.d3d12.debug` | 56 / 83 | baseline under the debug layer | 57.1 |
| P6 | 1x `fsr` + `gpu.d3d12.debug` | 258 / 375 | same as P2 | 60.0 |

- **D3D12 debug layer (P6):** output captured with a DBWIN listener, filtered to the game's pid. FSR and bilinear give the identical 4 lines, all
  `CREATERESOURCE_STATE_IGNORED` warnings for buffers at startup (SDK code, not the presenter). **No errors**, none from the intermediate textures,
  barriers or RTV/SRV indices.
- **Logs:** no presenter errors. The only `E` line, "indirect buffer failed to execute a packet", is at quit in every run, baseline included.
- **fps:** vsync caps every variant at 60, so this shows no drops, not the effect's cost in ms.
- The metric compares separate runs, so frame content differs slightly (the alley shot most); the crates crops line up and were compared by eye.
- **Not covered:** P5 (two EASU passes at 4K needs a 4K screen or DSR, a system change not allowed on the PC; the Vulkan path was run at 4K on Linux),
  and the live `present_effect` switch (needs the settings-menu entry; the per-paint rebuild was checked on Linux).
- **Next (manager):** stack `e8cc62c` on `eatlead/main` (cherry-picks cleanly), move the submodule pin, add the settings to the PC settings menu,
  and add FidelityFX CAS and FSR to the game's NOTICES.
