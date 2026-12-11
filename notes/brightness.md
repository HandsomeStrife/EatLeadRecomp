# "Seems a bit dark" vs the Xbox 360: investigation

Playtest feedback: the port looks a bit darker than the game on a 360. This note checks whether that is a real error in
how the port turns the game's final image into PC output. Investigation only: nothing in the repo or the SDK was changed.
Checked against main `2b13a5a` and its pinned SDK `f0c1a4a`.

## Verdict

**There is no double gamma step and no skipped step. The port sends exactly what a 360 sends to an HDTV.** The code
proves it, and a capture of the real presented window confirms it. Xenia makes the same choice on purpose.

The darkness can still be real, depending on the monitor. The 360 encodes its picture for a TV (BT.709). That encoding
keeps near-black detail in a linear "toe" at the bottom of the curve, and the toe needs a display that decodes it.
- **A true sRGB monitor** shows the port's shadows within a few percent of a 360 on a standard TV.
- **A monitor that decodes with a plain 2.2 power** (a common factory and gaming default) crushes the toe. Tones in the
  bottom ~5% come out 3-10x darker than on the TV.
- **TVs are usually run brighter** than desktop monitors, and often have "dynamic contrast" or black-level boosts.

So this is display and preference territory, not a bug. Remedies, in order:
1. The game's own Gamma slider, which the one-settings-menu branch (PR #43) already adds as Display > Brightness.
2. Optionally, a **Display type** row: "TV (like the console)" (today's output) or "PC monitor". "PC monitor" uses the
   curve the 360's own D3D uses for an sRGB display. Small SDK change, low risk.

## 1. How the final image becomes PC output

The chain, with evidence for each step:

1. **The game builds its gamma ramp** (`sub_820E3C30`, `eatlead_recomp.65.cpp`). The function runs when the dirty flag
   `u8 [0x8244DDF7]` is set, and it reads Gamma from `f32 [0x82411674]`. These are the "two stores" in
   notes/options-merge.md. The constants come from `recomp/image.bin`:
   `exponent = 1 / (Gamma * 0.5 + 1.0)`; for i in 0..255: `ramp[i] = clamp(pow(i / 255, exponent) * 1023, 0, 1023) << 6`.
   - The same ramp goes to R, G and B. It is then passed to D3D `SetGammaRamp` (`0x822709F8`, flags 0).
   - At the default Gamma of 0.40 the exponent is 1/1.2 = 0.833, a mild brightening. Gamma 0 gives exponent 1
     (identity) and Gamma 1.0 gives 0.667.
2. **The 360's D3D adapts the ramp to the display.** This step is easy to miss. `SetGammaRamp` calls `0x8227E3D0`,
   which passes every ramp entry through a 1024-entry table from `0x8227E250`. That table is built from the kernel's
   `VdGetCurrentDisplayGamma(&type, &power)` (import `0x823B406C`). For each 10-bit value v:
   `out = encode_display(sRGB_decode(v))`.
   - `0x8227E0F0` is sRGB (constants 0.04045, 12.92, 2.4, 1.055, 0.055).
   - `0x8227E1A0` is BT.709 (constants 0.081, 4.5, 0.45, 1.099, 0.099, 0.018).
   - Type 1 (sRGB) cancels out to identity. Type 2 (BT.709) re-encodes for an HDTV. Type 3 uses a pure power.
   - In short, the console treats the title's ramp as "for an sRGB display" and converts it for the display it is
     connected to.
3. **The SDK answers type 2, BT.709 (HDTV).** `src/kernel/xboxkrnl/xboxkrnl_video.cpp:40`:
   `constexpr u32 kDisplayGammaType = 2; constexpr f64 kDisplayGammaPower = 2.22222233;` (hardcoded, no setting).
   - Xenia does the same by default (`kernel_display_gamma_type` = 2, changed to 2 in a 2020-12-31 settings update),
     with the comment "BT.709 on modern monitors and TVs looks the closest to the Xbox 360 connected to an HDTV."
     Source: xenia-project/xenia master `src/xenia/kernel/xboxkrnl/xboxkrnl_video.cc`.
   - Xenia lets the user pick 1 (sRGB) or 3 (a power). The SDK made the value a constant.
4. **The SDK applies the table at swap.** `D3D12CommandProcessor::IssueSwap` (and the Vulkan equivalent):
   - An 8_8_8_8 frontbuffer uses the 256-entry table; 2_10_10_10 uses PWL.
   - Eat Lead's frontbuffer is **format 6, k_8_8_8_8** (every autoplay screenshot log line says so), so the table path
     is right.
   - The shader is Xenia's `apply_gamma_table`: it indexes by the 8-bit value and writes the 10-bit ramp entry.
     There is no pow and no sRGB math.
5. **Presenter and swapchain: no further curve.**
   - Guest output is `R10G10B10A2_UNORM` (D3D12) or `A2B10G10R10_UNORM_PACK32` (Vulkan).
   - The swapchain is `B8G8R8A8_UNORM`, **not an sRGB format**, with `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR` on Vulkan.
     Values reach the monitor unchanged, which is right because they are already gamma-encoded.
   - No sRGB views are used anywhere on the output path, so no hidden second conversion either.
6. **FSR / CAS.** The fork's presenter effects (`f0c1a4a`, merge of eatlead/presenter-fsr-cas) are Xenia's
   `guest_output_ffx_*` shaders. Only bytecode is in the SDK, not source.
   - In Xenia's source, CAS squares on input and takes the square root on output, so it is round-trip neutral.
   - FSR EASU/RCAS work on the encoded values as AMD intends.
   - Both are resampling and sharpening, with no change to average brightness. The optional dither variants add noise
     around zero.
   - The FSR source was not read (Xenia's file 404'd on the raw URL); its brightness neutrality is inferred from the
     AMD algorithm, not measured.
7. **Render targets.** Xenia's `gamma_render_target_as_srgb` / `as_unorm16` options change how the 360's internal
   "gamma" (PWL) render targets are stored and blended, not the output curve. The SDK maps
   `xenos.gamma_render_target_as_unorm16` (default on, the accurate path).
   - Upstream fixes in this area (xenia-canary #1072, #1119) were about blending and resolve accuracy in specific
     titles. Nothing suggests Eat Lead is affected, and none of it changes average brightness the way the reports
     describe.

**Limited vs full range (16-235).** The port outputs full range (0-255) on a full-range PC link, which is right. A 360
on "Standard" reference levels sends 16-235 and the TV expands it, so it shows the same on a correctly matched TV. A
mismatch looks *washed out* (limited shown as full) or *crushed and darker* (full shown as limited). The second is
worth checking on the tester's PC if it uses HDMI to a TV or monitor: GPU control panel "Output dynamic range"
Full vs Limited, and the display's "HDMI black level".

**What a 360 vs the port shows, in theory.** Relative light output in % of white, game frame value in, default Gamma:

| frame value | code sent (type 2, today) | code if type 1 (sRGB) | today on an sRGB monitor | today on a 2.2-power monitor | type 1 on an sRGB monitor | 360 on a TV (BT.1886 2.4, 1000:1) |
|-|-|-|-|-|-|-|
| 8 | 5 | 14 | 0.16 | 0.02 | 0.45 | 0.20 |
| 16 | 11 | 25 | 0.35 | 0.11 | 1.00 | 0.38 |
| 32 | 29 | 45 | 1.26 | 0.87 | 2.65 | 1.33 |
| 64 | 65 | 81 | 5.35 | 5.01 | 8.14 | 5.49 |
| 128 | 132 | 144 | 23.1 | 23.5 | 27.7 | 23.3 |
| 192 | 195 | 201 | 54.6 | 55.5 | 58.6 | 54.8 |

- Today's output on a proper sRGB monitor tracks the 360-on-TV column within a few percent: no error.
- On a 2.2-power monitor the bottom rows collapse.
- Type 1 is visibly brighter everywhere below mid-grey.

## 2. The game's Gamma setting

- **Default 0.40.** `OnProfileResetPlatform` sets it at boot, and the profile record's default agrees (notes/options-merge.md).
- **Step 0.05.** Range 0.0-1.0 as used by PR #43 (`eatlead_game_options_logic.h`: `{kGamma, 9, ..., 0.0, 1.0, 0.40}`).
  I did not measure the retail slider's ends independently.
- **Effect.** Exponent 1.0 (Gamma 0) down to 0.667 (Gamma 1.0), applied before the display conversion.
  - Raising Gamma lifts shadows strongly. At Gamma 1.0, a frame value of 16 is sent as 24 instead of 11, which is 2.7x the light on an sRGB monitor.
  - Mid-tones stay closer to where they were.
- **Does the port honour it?** Yes, on main as well. The retail Options screen runs console op 14, which performs the
  two stores; the next frame rebuilds the ramp, and the capture below shows that ramp at the swap.
  - PR #43 sets the same two stores from PC Settings and hooks the setter `0x820B1330`.
  - Both go through step 2, so the Brightness row keeps working whatever display type is chosen.

## 3. Measurements (headless Vulkan, lavapipe)

**Method.**
- The build was main's Release (`2b13a5a`, in matt-hazard-wt/main-verify), run with `--gpu.driver=vulkan` on lavapipe
  under its own Xvfb, under `flock /tmp/eatlead-game.lock`, from a fresh profile.
- Two images per scene:
  1. **The game's own frame**: the autoplay `screenshot`, read from guest memory *before* the gamma table and presenter.
  2. **The real presented window**: an X screenshot (`import -window root`), *after* the gamma table, presenter and
     swapchain.
- Game frames were taken 6 s before and after each window grab. Only pixels identical in both frames are compared, so
  animation does not pollute the fit.
- The "candidate" numbers apply the exact per-value change the candidate would make to the window image. Each step in
  the chain is a 1-D per-value curve, so this is what the candidate would present, without rebuilding the SDK.
- Screenshots stayed in the session scratch folder and are deleted.

**Is today's curve what the code says? Yes.** Title screen, 94% of pixels static, green channel (game frame value →
presented value):

| frame | 4 | 8 | 16 | 24 | 32 | 48 | 64 | 96 | 128 | 160 | 192 | 224 |
|-|-|-|-|-|-|-|-|-|-|-|-|-|
| presented (measured) | 3 | 5 | 11 | 20 | 29 | 48 | 65 | 99 | 131 | 163 | 195 | 225 |
| model: ramp + BT.709 (type 2) | 2.8 | 5.1 | 11.4 | 19.8 | 29.4 | 47.8 | 65.4 | 99.3 | 132.1 | 163.9 | 195.1 | 225.7 |
| model: ramp only (type 1) | 8 | 14 | 25 | 36 | 45 | 63 | 81 | 113 | 144 | 173 | 201 | 229 |

- Mean error: 3.3/255 for the type-2 model, 4.5 for identity and 13.1 for type 1. The mean is inflated by
  anti-aliased edges; the per-value medians above are within one level.
- So the game's ramp is applied, it is applied once, and the only other step is the 360's own BT.709 conversion.
- Notice the shape. Near black, the presented value is *below* the game's own frame (16 → 11): the BT.709 toe darkens
  the deepest tones, while the game's ramp lifts the mid-tones.

**Brightness.** Mean luma is on the 0-255 code scale. "Light" is the mean relative light on an sRGB monitor.
"Near-black" is the share of pixels below code 16.

| scene / pipeline | mean luma | light | median | near-black |
|-|-|-|-|-|
| Title, today (type 2, Gamma 0.40) | 50.1 | 7.5% | 34 | 35% |
| Title, candidate "PC monitor" (type 1) | 62.0 | 9.3% | 50 | 19% |
| Title, Gamma 0.70 (type 2) | 57.7 | 8.9% | 44 | 28% |
| Title, Gamma 1.00 (type 2) | 64.9 | 10.2% | 54 | 22% |
| Title, Gamma 0.00 (type 2) | 39.9 | 5.9% | 21 | 45% |
| Main menu, today | 17.8 | 1.8% | 4 | 70% |
| Main menu, candidate type 1 | 25.1 | 2.5% | 11 | 55% |
| Main menu, Gamma 1.00 (type 2) | 28.3 | 3.2% | 10 | 56% |

- The main menu animates its lighting (only 30% of pixels static), so it gives brightness numbers but no curve fit.
- **In words (title):**
  - "PC monitor" (type 1) lifts the dark metal panels around the logo from near-black to a visible brushed texture,
    and the top corners lose their heavy vignette.
  - The logo and highlights barely change.
  - The picture looks flatter and a little washed out next to today's, which has deeper, "TV-like" blacks.
  - Gamma 0.70 on today's curve lands between the two. It keeps the deep blacks but opens the shadows: about
    two-thirds of the way to type 1 in average brightness, under half in near-black share.
- A gameplay scene was not captured. Lavapipe under today's host load missed the suite's menu timings, and the server
  was then limited to one game at a time. The curve is per-value and scene-independent, so the title fit carries over;
  gameplay brightness numbers would only differ in how much of the image is dark.

**Side finding, not brightness.** The Linux Vulkan build on lavapipe aborts (SIGABRT) at shutdown, after `quit`.
- The abort happens inside lavapipe's `free`, called from `librexgpu-xenos-vulkan.so` teardown, right after
  "indirect buffer failed to execute a packet".
- `port/run/boot-vulkan.out` (12-07) shows the same line at exit.
- Exit-time only, Linux/Vulkan only, nothing to do with this note. Worth a ticket if Linux Vulkan ever matters.

## Recommendation

**No pipeline error to fix.** The port reproduces the 360's HDTV output exactly, and on a proper sRGB monitor that
looks like a 360 on a TV. The report is most likely the tester's monitor (2.2-power decoding, or a range mismatch) or a
brighter-run TV in their memory.

1. **Ship the brightness slider.** PR #43's Display > Brightness row is the game's own Gamma, so it already covers
   this. Coordination note for PR #43 (no edits made to that branch):
   - Consider a hint such as "If dark areas look too dark, raise this".
   - The row's 0-1 range is enough: 0.40 → 0.70 gives the darkest tones about 1.6x the light, and 1.0 about 2.7x.
2. **Optional: a "Display type" row with TV (like the console) / PC monitor.**
   - **What it does:** "TV" is today's type 2 (the default, console-accurate and the same as Xenia). "PC monitor" is
     type 1 (sRGB), which the 360's own D3D defines as identity: the game's ramp reaches the monitor as is.
   - **Effort:** about half a day plus review.
     - SDK: turn `kDisplayGammaType`/`kDisplayGammaPower` back into settings (as Xenia's cvars), or add a setter. About
       10 lines, plus a unit check of the value passed to the guest.
     - Port: a setting and a row. It applies live through the same two stores as Gamma: set the dirty flag, the game
       rebuilds its ramp, and D3D re-reads `VdGetCurrentDisplayGamma`, because `0x8227E250` caches its table by
       (type, power) and rebuilds when either changes.
   - **Risk:** low. It only changes the 256 values of the swap-time table, never rendering. The failure mode is "too
     bright or too dark", recoverable from the same menu.
   - **Default:** keep TV. It is the console's behaviour and Xenia's default, and switching it would make the game look
     washed out to anyone on a properly calibrated display who remembers it from a TV.
   - **Alternatives:** a "TV-like curve" for monitors needs no new curve: type 2 *is* the TV-like curve. A free power
     (type 3) adds little over the Gamma slider. Recommend not shipping more than these two choices.
3. **Don't add a separate presenter-side brightness or gamma pass.** The game's Gamma and the display type already sit
   at the one correct place in the chain (the swap-time table). A second curve in the presenter would stack with them,
   and would also act on the PC Settings overlay's look.

## What to compare by eye on a real monitor (Dan's PC, when free)

All on D3D12, fullscreen, FSR/CAS off first, then on.

1. **Monitor mode.** Note whether the monitor is in an sRGB mode or a gaming/standard mode (2.2), and the GPU
   driver's output range (Full) and colour depth.
2. **Title screen, default Gamma 0.40.** The dark metal panels around the logo should show texture, not flat black. A
   360 on a TV shows the panel rivets and brushed texture.
3. **Level 1 interior (after the opening cutscene).** Corners and shadowed walls: can you make out detail at the
   bottom of the image?
4. **The level-1 cutscene.** Faces in shade.
5. **Brightness row (PR #43 build).** Step 0.40 → 0.55 → 0.70. Note the value at which it "looks like the 360" from
   memory. If it is consistently around 0.6-0.7, that argues for the Display type row.
6. **FSR/CAS on vs off** at the same spot. There should be no brightness change, only sharpness.
7. If possible, the same scene on a TV over HDMI from the PC. If the port then looks like the 360, the difference is the
   monitor, and the slider or display type is the answer.

# The Display type row (feat/display-type, 2026-12-11)

Dan approved option 2 above. PC Settings > Display gets **Display type**: **TV (like the console)** (the default, today's
output, unchanged) or **PC monitor**. Help text: "If dark areas look too dark on your monitor, try PC monitor, or raise
Brightness. Changes straight away." All five languages (French, German, Italian, Spanish are drafts like the rest).

## What changed

**SDK (fork HandsomeStrife/rexglue-sdk, branch `eatlead/display-gamma-type`, one commit `3f78115` on v0.13.1, as the
earlier eatlead/* branches are):**
- `kernel.display_gamma_type` (u32, default 2, 0-3) and `kernel.display_gamma_power` (f64, default 2.22222233, 1-3)
  in `KernelSettings` replace the two constants in `xboxkrnl_video.cpp`. Same values and meaning as Xenia's
  `kernel_display_gamma_type` / `_power`.
- `VdGetCurrentDisplayGamma` reads them on every call. Nothing else in the SDK uses them.
- Unit test (`xam_test.cpp`, `[kernel][video]`): the export reports 2 / 2.22222233 by default, follows a change of type
  and power, and refuses type 4.
- Docs: both settings in `docs/site/pages/reference/cvars.md`.

**Port:**
- The row is a plain choice on `kernel.display_gamma_type`: TV = 2, PC monitor = 1 (`eatlead_display_type_logic.h`).
  With an SDK that lacks the setting the row hides itself, like any other unregistered setting.
- **It applies live, the next frame.** The SDK setting alone is *not* enough: the game converts its ramp for the display
  type only when it rebuilds the ramp (boot, or a gamma change). So `eatlead_display_type.cpp` watches the setting's
  generation from the world-tick frame callback (game thread, also while paused, so also with PC Settings open) and, when
  it changes, sets the game's ramp-dirty flag `u8 [0x8244DDF7]`. The game then rebuilds the ramp with its own gamma value
  and its D3D re-reads the display type (its conversion table is cached by type and power). Logged as
  `eatlead: display type <n>: gamma ramp rebuild requested`.
- No restart, so the row is not tagged Restart and is not in the restart banner.
- Not in `kTitleSettingDefaults`: the SDK default (2) is ours.

## Tests
- **Unit** (`settings_menu_logic_test`, `TestDisplayType`): the row is on Display, TV is the first choice and sets 2, PC
  monitor sets 1, the default is TV, Right switches and Y resets, French label, applies live (no Restart tag, nothing
  pending), the help says so, hidden without the setting. `RampRefresh`: starts from the setting's state at `Install()`
  (App::OnInit, before the game runs); no rebuild while unchanged or when the setting disappears; one rebuild per
  change, including a change before the first frame (review of #47, finding 1).
- **Headless** (`port/tests/headless/display_type_suite.sh`, lavapipe, X grab of the presented window):

| Run | Grab | Mean luma |
|-|-|-|
| S | title, TV | 50.3 |
| S | title, PC monitor (switched live) | 62.3 |
| S | title, back to TV | 50.4 |
| B | title, booted with PC monitor | 61.8 |

  A repeat run after the mutations gave 49.9 / 62.0 / 50.2 / 62.3. The investigation's 50.1 / 62.0 above are reproduced. A GPU (RADV) present to Xvfb grabs as black, so the suite pins
  lavapipe; and the title fades in over tens of seconds there, so the first grab waits 90 s.
- **Mutations, each run and restored:**

| Mutation | Result |
|-|-|
| SDK: `VdGetCurrentDisplayGamma` answers 2 whatever the setting | SDK unit test red (3 assertions); suite S and B red (PC monitor 50.4) |
| Port: the ramp-dirty flag not set on a change | suite S red (PC monitor 49.9 switched live); B still passes, as expected |
| Port: TV's value 1, PC monitor's value 3, the choices swapped, a rebuild on first sight, never a rebuild, the row tagged Restart | unit test red for each |
| Port (after review): the install state ignored, the 4451b66 rule (no rebuild on first sight), the setting going away counted as a change, the last frame not remembered | unit test red for each |
| SDK (after review): `display_gamma_power` range widened to 0–3 | SDK unit test red |

## What's needed to ship it (manager's call)
- Merge `eatlead/display-gamma-type` into the fork's `eatlead/main` (it merges cleanly onto 306e250; tested as a local
  merge, `v0.13.1-14-g5f85233`, not pushed), then move the port's submodule pin to the new `eatlead/main` and set
  `EATLEAD_SDK_MIN_PATCHES` in `port/cmake/EatleadSdkVersion.cmake` to the new count (14 if nothing else lands first),
  with its comment, and rebuild the shared SDK install.
- Until then this branch builds against today's pinned SDK and simply shows no Display type row.

## Merging with PR #43 (feat/one-settings-menu)
- #43 adds **Brightness** at the same place (after Keep aspect ratio), so `eatlead_settings_menu_rows.cpp` has one small
  conflict. Resolution: keep both, **Brightness first, then Display type** (the help text points at Brightness).
- Everything else merges cleanly with #43 (the CMake source list and the test's `main()` were placed to avoid it). #43
  has its own conflicts with main that are not from this branch.
- The help mentions Brightness, which exists only once #43 is in. If this lands first, the game's own Options gamma is
  the brightness control until then.

## To compare by eye on a real monitor (Dan's PC; not done here)
1. D3D12, fullscreen, title screen: switch TV → PC monitor → TV in PC Settings. The picture must change at once, with no
   flicker or black frame, and TV must look exactly as before this build.
2. The dark metal panels around the logo: texture visible with PC monitor, deep blacks with TV.
3. Level 1 interior after the opening cutscene, and faces in shade in that cutscene: both types.
4. With PC monitor, step Brightness (with #43) 40% → 70%: shadows open further and nothing clips to white early.
5. Quit and restart with PC monitor chosen: it is still PC monitor, and the first frames are already the brighter curve.
6. Pause menu and PC Settings overlay: the overlay's own colours should not change with the setting (it is drawn after
   the gamma table).
7. FSR/CAS on: no change in brightness, only sharpness, for both types.
