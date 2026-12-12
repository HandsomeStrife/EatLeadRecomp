# Sharper title logo at 1080p/1440p/4K: investigation (2026-12-11)

Investigation only: no code changed. Linux headless runs used a Release build
of main (130251d) on this server's Vulkan (Radeon 780M iGPU, RADV) under Xvfb. Dan's PC was not used.
Every extracted or upscaled image stayed in the session scratchpad and was deleted afterwards.
**Nothing derived from the game's art is in this note, the repo or anywhere else.**

**Hard rule (same as the disc icon, notes/app-icon.md "Not ours to ship"):** the logo is the
publisher's art. We never ship, commit or upload the original or any upscaled or derived
version. Anything derived is made on the player's PC from their own disc, and it stays there.

## TL;DR
- The title-screen logo is **one 512x256 DXT5 (k_DXT4_5) texture with a single mip level.**
  It is not vector art, not a Flash/Scaleform movie and not a video. It lives in the front-end map
  `Maps/CE314EA5F3F1F99E.map` as asset `ui_mainloader_logo`: 128 KiB at file offset `0x2393031`,
  stored GPU-ready (Xenos 2D-tiled, 8-in-16 endian). Byte for byte it is what the GPU reads from
  guest memory (guest physical `0x0AE77000`).
- It's drawn by the game's UI (widget `ui_main_screen_logo`, **720x480** in the 1280x720 UI space)
  as one textured quad. So the 512x256 texture is **stretched anamorphically**: 1.41x across and
  1.88x down at 720p. At the shipping 2x internal resolution that becomes 2.8x by 3.75x, and at
  4K output with 3x internal it's 4.2x by 5.6x. The art also has hard, aliased alpha edges and DXT
  block noise. No filter can put back detail that isn't in the texture.
- **Recommendation: (b), local AI upscale through a texture-replacement hook in the SDK.**
  Real-ESRGAN `x4plus` runs on the player's GPU. It took 24 s on this iGPU for the whole logo
  (8 s with the smaller anime model). It gave clean, straight letter edges and correct, legible
  subtitle lettering. Effort: **about 2 to 2.5 weeks.** The hook is the "replace" half of the
  HD-pack plan (graphics.md section 5a), so it is the foundation that feature needs anyway.

## 1. How the logo is drawn

### Where it is
- **Title screen ("Press the START button", `DG_Splash`):** a 2D UI image.
  - Widget `ui_main_screen_logo` (record at map offset `0x2392E94`) carries floats 720.0 and 480.0, its size in UI units.
  - It references the texture asset `ui_mainloader_logo` (record at `0x2392FC8`, pixel data from `0x2393031` to `0x23B3031`).
  - That name occurs only in the front-end map, not in the `.gam`, the regions or the loading screens.
- **Main menu:** the same logo also appears as a **3D prop**, angled on a sign behind the menu:
  - `PROP_MainMenu_Title`, mesh `Art\Objects\o_main_menu_title_d.max`, a 4-vertex `Plane01` with material and texture `o_main_menu_title_d`.
  - That is a separate texture. I didn't dump it. It's probably the mipmapped 512x256 DXT5 created when the main menu opened (`0x17CC5000`).
  - The same pipeline covers it later, with a second entry.
- Not involved: the movies (`Movies/*.wmv` are the boot logos and the attract mode), LoadingScreens, and nxeart.

### How it was identified
1. Booted to the title with `--log.level=trace` (autoplay: wait for the front-end map, then take a screenshot).
2. The texture cache's "Created" lines list every texture. The title screen adds only four single-mip (UI) textures:
   - 1408x744 DXT5
   - 640x480 DXT5 (a quarter of the bronze frame, used mirrored)
   - **512x256 DXT5 (the logo)**
   - 256x256 k_8
3. A Python parent launched the game, so Yama ptrace_scope 1 let it read `/proc/<pid>/mem`.
   - It read those textures from guest physical memory (host `0x200000000` + GPU base).
   - It untiled them with the SDK's `GetTiledOffset2D`, swapped 8-in-16 and decoded the DXT.
   - Looking at them settled which one is the logo.
4. Searched the disc for those bytes. There is exactly one copy, at the offset above, and it is identical over all 131072 bytes.

### How it reaches the screen
- The UI quad is drawn into the guest's 1280x720 frame. That frame is rendered at
  `gpu.resolution_scale` (shipping default 2x2, so 2560x1440: `port/src/eatlead_title_defaults.h`).
- The texture is magnified by the **guest's own sampler**, through the host sampler made from the fetch constant
  (`vulkan/texture_cache.cpp:637`, `mag_linear` when the fetch says linear; the D3D12 path is the same).
  - The capture's soft step corners point to linear. I didn't log the fetch constant to confirm it.
  - The anisotropic override doesn't touch it (single mip).
- The frame then goes through the presenter: bilinear, CAS or FSR (presenter-fsr.md) to the window size.
- So the logo goes through **two upscales**: a plain bilinear magnification of a 512x256 DXT5, then the presenter.
  - The presenter can only sharpen what the first step already blurred and stair-stepped.
  - presenter-fsr.md measured CAS at +20 % edge energy on the logo: crisper, but the same pixels.

## 2. Options

### (a) Better scaling, no new art
- **a1. FSR at 1x internal** (`present_effect=fsr`, resolution scale 1): available today, no effort.
  - EASU upscales the whole 720p frame, so the logo's edges get a little cleaner.
  - It drops supersampling for the whole game, and it does nothing about the 512x256 to 720x480 stretch.
  - **Not worth it.**
- **a2. A per-texture filter at sample time** (bicubic or an edge-directed filter for this texture only):
  - Needs a translated-shader variant or a sampler override keyed to one texture, which is invasive in the shader pipeline.
  - A sharper kernel only sharpens the DXT noise and the stair-steps, which are in the source.
  - **Poor value.**
- **a3. A classical upscale at load time, in memory** (for example EASU+RCAS, or Lanczos with alpha-edge smoothing, run once when the texture is created):
  - Needs exactly the same replacement hook as (b). Nothing is written to disk and no binary ships.
  - About 1 day on top of the hook.
  - Cleaner than bilinear, but the staircase and block noise mostly stay.
  - A sensible stepping stone, or a fallback, but not the end state.

### (b) Local AI upscale (recommended)
**The upscaler.** Real-ESRGAN ncnn-vulkan (`xinntao/Real-ESRGAN-ncnn-vulkan`, last release 20220424, via the `xinntao/Real-ESRGAN` v0.2.5.0 assets).

- **Licences:**
  - The ncnn-vulkan front end is **MIT** (LICENSE checked: "Copyright (c) 2021 Xintao Wang").
  - Real-ESRGAN itself, which the weights come from, is **BSD-3-Clause** (GitHub API).
  - No separate licence is stated for the weights. Mirrors and model hubs all list them under the project's BSD-3.
  - ncnn is Tencent's: BSD-3, plus third-party notices in its repo.
  - Avoid community models such as 4x-UltraSharp (CC BY-NC-SA).
  - The MIT/BSD-3 texts go in THIRD_PARTY / NOTICES, the same as FidelityFX.
- **Size:**
  - The Windows zip is 45 MB. What we'd need from it:

    | File | Size |
    |-|-|
    | `realesrgan-ncnn-vulkan.exe` | 6.2 MB |
    | `vcomp140.dll` (MSVC OpenMP redistributable) | 0.2 MB |
    | `realesrgan-x4plus` model (.bin + .param) | 33.5 MB |
    | or `realesrgan-x4plus-anime` model | 9 MB |
  - So about 15 to 40 MB on top of the installer.
- **Speed, measured here** on a 780M iGPU, for the whole 512x256 at 4x:

  | Model | Time |
  |-|-|
  | `x4plus` | 24.4 s |
  | `x4plus-anime` | 7.7 s |
  | `realesr-animevideov3` | 1.7 s |
  | anime model on lavapipe (CPU) | 39 s |

  A discrete GPU should be several times faster.
- **Hardware:** any Vulkan 1.1 GPU (AMD, NVIDIA, Intel).
  - There is **no CPU mode** (`-g -1` gives "invalid gpu device").
  - Older Intel drivers have had fp16 or tiling trouble (the `-t` tile size and `-x` TTA flags are the knobs).
  - When it fails, the player just keeps the original logo.
- **Quality (judged by eye in scratch, described here only):**
  - **Bilinear 4x:** soft, with visible stair-steps on the letter diagonals and block noise.
  - **`x4plus`:** crisp, straight edges. It keeps the rusty, grainy metal look and the bullet holes. Best overall.
  - **`x4plus-anime`:** the cleanest edges, but it flattens the metal grain into a painted look.
  - **`animevideov3`:** only a little better than bilinear. Not worth it.
  - **Subtitle text:** "THE RETURN OF MATT HAZARD" stays correct and legible, with no invented glyphs.
  - **Alpha:** kept (RGBA in, RGBA out, edges clean against black).
  - **Not checked:** how it looks in-game through the 1.41 by 1.88 stretch. The 4x output (2048x1024) is still under the vertical size at 4K (1440 px) but far closer than 256.
  - Optional: resample the 4x result to the widget's aspect (for example 2880x1920 at 4K) before loading.

**Pipeline on the player's PC** (the disc-icon pattern: first launch, a setting, a file in the user's own folder):
1. Read 128 KiB from the player's disc (folder or ISO via the existing mount) at the known record.
   - Verify it with XXH3 before use. A different disc revision means a mismatch, so skip.
2. Untile and decode it to RGBA (C++: about 60 lines; the Python reference used here matched the GPU's own view).
3. Run the upscaler hidden, with a timeout and in the background. The game shows the original until it's done.
4. Check the output (size, alpha), then write it to the user/cache folder, for example `{app.cache_root}/derived/title_logo.png`.
   - Never next to the exe, and never in a problem report.
   - The uninstaller deletes it.
5. The setting: "Sharper title logo (made from your disc)", on by default if the run succeeds.

**The hook** (SDK fork, `pipeline/texture/cache.cpp` plus both backends):
- A replacement registry keyed by **XXH3 of the guest base bytes plus `TextureKey`** (format, size, tiling).
- When a match is found in `LoadTextureData`:
  - create the host image at the replacement size (RGBA8 with generated mips, or BCn later) instead of the guest size;
  - keep the guest-size `Texture` for bookkeeping and write-watch invalidation, so if the game reuses the memory, the hash no longer matches and it falls back.
- Sampling uses normalised coordinates, so a 4x image just works for this quad.
- Today `CreateTexture` sizes the host image as guest size times the draw scale only for scaled resolves (`vulkan/texture_cache.cpp` around line 1089, and the same in D3D12). That is the place to add a per-texture override.
- **It's the same foundation an HD texture pack needs** (graphics.md section 5a "Replace mode"). A pack adds on top:
  - dump mode;
  - a hash-to-file index over a `mods/textures/` folder;
  - DDS/BCn loading with authored mips;
  - async loading;
  - about 1 more week.
- **Tests:**
  - a hash mismatch must fall back to the original;
  - mutation-test that, and test with the setting off;
  - a headless screenshot comparison (old and new frames in scratch only).

### (c) Other ideas
- **Run the model in-process with ncnn as a library** (ncnn BSD-3, plus the MIT Real-ESRGAN wrapper code) instead of a separate exe.
  - No unsigned extra exe for antivirus to flag, and one Vulkan device setup we control.
  - +2 to 3 days of build work.
  - Worth it if Defender flags the bundled exe.
- **Installer step instead of first launch:** the installer already rebuilds the shader cache from the disc with a progress screen, and it could do this too.
  - First launch is simpler: no installer UI, retries on a new GPU, and the same shape as the disc icon.
- **The main-menu 3D prop** (`o_main_menu_title_d`) through the same path, as a second entry. It has mips, so generate them after the upscale.
- **Redrawn or vector art:** ruled out. It would be our derived work, shipped.

## 3. Recommendation and effort
**(b) via the SDK replacement hook, run at first launch on the player's GPU, with `realesrgan-x4plus`.**

| Step | Effort |
|-|-|
| Replacement hook, Vulkan + D3D12, hash-keyed, with fall-back and tests | 4-6 d |
| Disc read + untile/DXT5 decode in the launcher | 1 d |
| Bundle and run the upscaler, validate output, setting, uninstall cleanup, notices | 2-3 d |
| Windows test on Dan's PC (and an Intel/NVIDIA machine if available) | 1-2 d |
| **Total** | **about 2-2.5 weeks** |

**Risk: low to medium.**
- The hook sits on the texture hot path, but it is one hash lookup per texture creation.
- Upscaler failure is harmless: the original logo stays.
- The licence position is clean (MIT and BSD-3).
- The stretch to 720x480 is the guest's, so the only visible change is sharper pixels.

**Fallback if the AI step is cut:** a3 (EASU at load time) through the same hook, for about 1 week in total.
