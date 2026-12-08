# Review: FSR 1 / CAS presenter, SDK branch eatlead/presenter-fsr-cas at e8cc62c (2026-12-08)

**Scope:** the one commit on v0.13.1:
- `presenter.{h,cpp}`: the paint config and the effect chain
- the D3D12 and Vulkan paint loops and their init
- 14 shader headers, `xenos_settings.h`
- the licence files, the install rule and the third-party page

**Method:**
- Fetched Xenia `95a5c3e` (presenter sources and shader bytecode only) into the scratchpad and compared against it line by line.
- Diffed the shader arrays word for word.
- Ran the bilinear default old against new on Linux (Vulkan, lavapipe, Xvfb). The same port binary was run with the presenter SDK libraries,
  then with the `sdk-shared` libraries (65a50da). The binaries and screenshots were deleted afterwards.
- Dan's PC not touched. Nothing committed or pushed.

## What I checked and found sound

### Shaders: exactly Xenia's
- **DXBC:** all 7 new arrays are byte-identical to Xenia's.
- **SPIR-V:** I dropped the debug opcodes (OpSource*, OpName, OpMemberName, OpString, OpLine, OpNoLine, OpModuleProcessed) from Xenia's
  words. All 7 are then word-identical.
- **Push-constant layouts:** the SPIR-V member offsets match the C++ structs placed after the 16-byte rectangle:
  - CAS sharpen: 16/24
  - CAS resample: 16/24/32
  - EASU: 16/24
  - RCAS: 16/24

  The structs are the same as Xenia's.

### The effect chain (`GetGuestOutputPaintFlow`): same as upstream
- These all match Xenia line for line:
  - the EASU pass loop, the clamp to the largest render target, and the RCAS
  - CAS sharpen versus resample
  - the bilinear tail with its clamp
  - dithering on the final effect only
- **Bilinear only:** the dither rule adds `effect_count > 1`, which is false when bilinear is the only effect, so the old rule is unchanged.
- **The RTV fix is real.** Xenia sizes the intermediate RTV range by `kGuestOutputMailboxSize - 1`, which is 2. Its loop writes up to
  `kMaxGuestOutputPaintEffects - 1`, which is 5. The SDK sizes it by 5: the longest chain is 4 EASU passes, then RCAS, then bilinear, which
  needs 5 intermediates. The SRV range and the Vulkan descriptor sets (pool sizes and maxSets) use the same bound.

### D3D12 paint loop: resource states and lifetimes are consistent
- **States:** the intermediates are created in PIXEL_SHADER_RESOURCE. Each one moves to RENDER_TARGET only for its own pass:
  - the first one before its pass
  - the later ones, merged with the previous pass's switch back from RTV to SRV

  The back buffer is acquired in the last intermediate's barrier batch. Every intermediate ends the frame back in PIXEL_SHADER_RESOURCE.
- **Source views:** effect `i` reads intermediate `i-1`, or the mailbox SRV when `i` is 0.
- **Resize and setting changes:** a texture whose size changes is released only after `AwaitSubmissionCompletion` of its last use, and its
  SRV and RTV are rewritten then. A texture that's no longer needed (fsr changed to bilinear) is freed once its last use completes. Until
  then it is kept and checked again next frame.
- **The heaps** are created once, in the surface-independent init, so no reconnect loses the descriptors.
- **A failed texture creation** shows no guest output for that frame and leaves the states consistent.

### Vulkan paint loop
- **Render pass:** the intermediate pass goes from UNDEFINED to SHADER_READ_ONLY. Its external dependencies are shader read → color write,
  and color write → shader read, which covers the hand-off to the next pass and to the final swapchain pass.
- **Images:** they have COLOR_ATTACHMENT and SAMPLED usage. Framebuffers are created and destroyed together with their image.
- **The framebuffer-failure fix** (drop the image too) is right. Without it the next frame would find an image of the right size and use a
  null framebuffer.
- **The expand workaround** is now limited to a single bilinear pass. Bilinear is still handled exactly as before (see P3 for the others).

### Live settings
- `ConsumeGuestOutput` rebuilds the config on every paint, under its mutex.
- The `std::string` `Get()` returns a copy made under the setting's own lock, so a settings-menu write can't race the read.
- The scalars are atomics.
- `Allowed` and `Range` refuse bad values. The setters clamp again and drop NaNs.
- Nothing else sets the config, so no tool override is lost.

### Off means unchanged: confirmed byte-identical
- **Analytically:** with `bilinear`, the flow is one effect with the same size, offset, constants, pipeline description, root signature or
  layout, barriers, viewport and letterbox clears as before. Neither backend creates an intermediate or issues any extra command.
- **Empirically (Vulkan):**

  | Comparison | Result |
  |-|-|
  | old SDK vs new SDK, same port binary, default settings, two runs side by side | two distinct menu frames (`7bbe5a`, `6953c5`) are **pixel-identical** |
  | earlier intro frames | differ only by the timing of the fades (load average 43, so the timing varies), never in steady content |
  | exit | both exit 0 |

- **The only change when off is at init:** 10 more D3D12 PSOs (4 intermediate, 6 final), or 4 intermediate Vulkan pipelines and one render
  pass, plus 4 root signatures (see P4).

### Licences
- MIT texts for CAS (© 2020) and FSR (© 2021) are in `docs/licenses`, installed to `licenses/FidelityFX-*`, and have rows on the third-party
  page with the commits.
- Every new header carries both the Xenia (BSD-3) and the AMD notices, plus the provenance.
- That is enough for MIT attribution in binary form, **as long as the game's distribution carries those files.** The game's NOTICES and
  installer must add FidelityFX CAS and FSR (already listed in "Next" in `presenter-fsr.md`). This is a requirement before the first release
  that ships this SDK.

## Findings

**P1. Low/Medium: nothing tests the chain logic.**
- No unit test touches `GetGuestOutputPaintFlow` or the config, so mutation testing has nothing that could catch a change.
- These would all pass every suite:
  - an off-by-one in the EASU loop
  - a lost clamp
  - dithering on an intermediate
  - a chain longer than the RTV range (the exact bug fixed here)
- Only a visual run would catch them.
- **Fix:** move the chain construction (everything after `output_width/height`) into a static function of (frontbuffer size, output size,
  max RT, config), and test it:
  - 720p→1080p: EASU + RCAS
  - 720p→4K: 2 EASU passes + RCAS
  - 720p→8K at 1 pass: EASU + RCAS + bilinear
  - 2x→1080p: CAS resample
  - 1:1: CAS sharpen
  - dithering only on the final effect
  - `effect_count - 1 <= kMaxGuestOutputPaintEffects - 1` for the worst case
  - bilinear alone equal to the old single effect

**P2. Low: the settings reference isn't updated.**
- `docs/site/pages/reference/cvars.md` says it "lists every setting that the SDK registers", but it has no row for the four new
  `gpu.xenos.present_*` settings.
- **Fix:** add the rows, with the defaults and ranges from `xenos_settings.h`.

**P3. Low: the Vulkan expand workaround doesn't cover fsr or cas.**
- The workaround fixes "output only in the top left" when the computed rectangle is smaller than the swapchain.
- With `fsr` or `cas` the final effect is never stretched. On a setup that triggers the workaround, those effects would show the image in
  the top-left corner.
- I couldn't find the commit that added the workaround (the history is squashed), so I don't know which setups trigger it. Lavapipe and the
  Windows D3D12 path don't.
- **Fix:** correct the output size before building the chain instead of after. Or at least allow it for a final bilinear that follows CAS or
  RCAS.
- **Worth one check on the Steam Deck** or any Linux setup that has logged "expanding final guest output rect".

**P4. Low/Info: the new pipelines can stop presenting even with bilinear.**
- Every new root signature, PSO and Vulkan intermediate pipeline is created at init with `REXUI_FAIL` / `return false`. A driver that
  rejects EASU would then lose the presenter even with `bilinear`.
- A missing pipeline at paint time sets `effect_count = 0`, which draws a black frame rather than falling back to bilinear.
- Upstream behaves the same and has shipped this since 2022 on a wide range of drivers, so the risk is small.
- **Fix:** make the FidelityFX pipelines optional at init (log and leave them null), and make the flow fall back to `kBilinear` when any
  stage of the chain is missing.

**P5. Info:**
- The 4K path (P5 in the plan) and the live switch are untested on D3D12. The live switch is a per-paint rebuild, which I read through, and
  the Vulkan 4K path ran on Linux.
- A resize with fsr on stalls the paint thread once, until the last use completes (`AwaitSubmissionCompletion`). Upstream does the same, and
  it only happens on a resize.

## Verdict: **merge** (stack onto eatlead/main)
- The shaders are exactly upstream's, and the chain and both paint loops match Xenia.
- The one upstream bug in the area (the RTV range) is fixed correctly.
- The resource lifetimes and states hold on the resize and setting-change paths.
- The bilinear default renders pixel-identical frames to the previous SDK.
- **P1 and P2** should follow soon. P1 is the cheapest way to protect the RTV fix.
- **P3** needs one check on the Steam Deck before fsr or cas is offered on Linux.
- **The game's NOTICES** must list FidelityFX CAS and FSR before a release ships this SDK.
