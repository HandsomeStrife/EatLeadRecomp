# 60fps investigation (2026-12-07)

This is a static, read-only analysis of `recomp/image.bin` (base 0x82000000). I used capstone 5.0.7 in
`tools/.venv`, plus my own lis/addi xref tracking and `.pdata` function bounds. Ghidra headless
ran out of memory on this box, so there is no decompiler output; everything below comes from disassembly.
Addresses are guest virtual addresses.

## TL;DR

- **Simulation uses a fixed step with no wall-clock dt.** Engine time is integer ticks at **600 Hz**: int `600` is at
  0x82000980 and float `1/600` at 0x82000984. Each frame advances the world by a constant
  **ticks-per-frame** stored at **0x824B4C40**. Its value is 20 (1/30 s).
- **Presentation is locked to 30 Hz by D3D PresentationInterval = 2**, chosen at device creation.
- **The engine already contains a dormant 60 Hz mode.** One settings field (settings object +0x10, value
  `1`) switches both halves together: PresentationInterval becomes 1 and ticks-per-frame becomes 10
  (600/60). Retail ships with the field set to 0.
- **Recommendation:** in the port, force that mode on with one hook (details below). Writing the patch takes
  about a day. The real work is QA for per-frame logic that ignores dt.
  Fixed-step plus interpolation is not needed, and a "hook dt" approach doesn't apply because no dt is measured.

## 1. Main loop and frame tick

Call chain (addresses are function starts):

```
entry 0x82269C10 -> main 0x82267F90 -> GameMain 0x822601D8
  -> 0x8214EC00  render init / D3D CreateDevice   (see section 2)
  -> 0x82260110  outer state loop: obj = 0x822399F0(); RunLevel 0x8225FBB8(obj); until quit flag 0x8243E449
       0x8225FBB8  level session: loop 0x8225FFB8..0x822600FC while 0x8209B248() (not quitting)
         -> 0x8225F9A0 -> 0x8225F8A8   ** gameplay frame loop **
```

**Gameplay frame loop: 0x8225F8A8**, loop body 0x8225F908-0x8225F984:

```
tpf = [0x824B4C40]                         ; ticks per frame (20)
do {
  quit = !0x8209B248()
  0x8225F2D0(level, tpf)                   ; pre-tick: input/camera/AI prep (calls 0x821116B0, 0x82239AC0, 0x821A2A20 ...)
  0x820B12B8(0); renderer->vtbl[1]()       ; begin frame
  ok = 0x8225E028(level, tpf)              ; WORLD TICK (below)
  renderer->vtbl[2](); 0x820B12B8(1)       ; end frame / submit
  0x8225F858(level)
  0x820E3DC0()                             ; PRESENT (below)
} while (!quit)
```

Sim and render run on one thread with no catch-up. A slow frame makes the game run slower
(on the 360 this showed up as slowdown, not frame skipping).

**World tick: 0x8225E028(level, tpf)**
- Unless paused, it does `gameTime [0x8244E9F0] += [0x824FA83C]`.
- It passes the same tick delta to the subsystem updates: 0x820AB538, 0x821101A8, 0x821A6760, 0x8225D8E0,
  0x82244648, 0x82245340, and 0x82135C00 (which takes ticks).

**Scaled dt: SetTimeScale 0x82167DC8(float s)**
- Stores `s` at 0x82419348 and sets `[0x824FA83C] = round([0x824B4C40] * s)`. This drives slow-mo and bullet time.
- Callers: 0x82175AB8, 0x82177370, 0x822170D8, and 0x8225FB78 (level start, s=1.0).
- 0x82216D28 also reads `[0x824FA83C] * 1/600`, which gives dt in seconds.

**Present: 0x820E3DC0** (13 call sites, including the gameplay loop, loading screens and the FMV loop)
1. QPC timestamps into 0x824DF738 (diagnostic only)
2. `0x822765B8(dev)` = D3D **SynchronizeToPresentationInterval** (tail-calls 0x822760E8 with r4=0)
3. `0x820A53A0(round([0x824114A8] * 600))`: per-present bookkeeping. It does `presentClock [0x8244EA14] += ticks`
   and `frameCounter [0x82411678]++`.
4. 0x820E3C30 (overlay), then `0x822765C0(dev, ...)` = D3D **Swap**, which calls VdSwap at 0x82276824.

## 2. Presentation interval: locked to 30 Hz

**Game side.** 0x8214EC00 builds D3DPRESENT_PARAMETERS at sp+0xA0, then calls CreateDevice (0x8226DFB0) at
0x8214EDBC. The fields it sets:
- 1280x720, A8R8G8B8 (0x18280186)
- `FullScreen_RefreshRateInHz` (pp+0x30) = 60 (0x8214ECEC)
- `PresentationInterval` (pp+0x34), stored at 0x8214ED68, is computed at 0x8214ECF0-0x8214ED60:
  ```
  s = [0x8244DD9C]                      ; global settings object
  PresentationInterval = (s == NULL || s->field_10 == 0) ? 2 : 1
  ```

**D3D side** (statically linked D3D):
- CreateDevice copies the 0x7C-byte present params to `dev+0x34E8` (0x8227D504), so the interval
  lands at **dev+0x351C**. That field is the D3DRS_PRESENTINTERVAL render state: state 0x178,
  setter 0x8226FBE8, table entry 0x824198B8 with default 0.
- 0x822760E8 (SynchronizeToPresentationInterval) maps the value to a vblank count: 0/1→1, 2→2, 4→3,
  anything else→0 (immediate). It encodes the count as `interval<<8 | threshold` and queues a GPU interrupt
  that targets the swap scheduler at 0x82275F38.
- The swap scheduler 0x82275F38 holds the flip until `lastSwapVBlank(dev+0x40AC) + interval <= vblankCount(dev+0x40A4)`.
  The vblank count is bumped by the vblank handler 0x82275E20, which the graphics interrupt
  callback 0x822799B0 calls. That callback is registered via VdSetGraphicsInterruptCallback at 0x8227D7CC.
- The game itself never calls the PRESENTINTERVAL setter. The only call is D3D re-applying the saved
  value at 0x8227D228.

**Result:** retail runs with interval 2, which is 30 Hz on a 60 Hz output. On ReXGlue this pacing comes entirely from
guest D3D counting emulated vblanks, so `gpu.vblank_rate` and the guest interval decide the frame rate together.

Other present paths, none of which change the conclusion:
- 0x8228B498 is a D3D watchdog thread, created by CreateDevice at 0x8228B930. If the frame event times out
  after 30 ms, it re-presents the last frame.
- 0x822FC7E8 (vtable slots at 0x82043190 and 0x820438A8) → 0x82276BD0 is a resolve+swap path. It also calls 0x822760E8 first.

## 3. How simulation time is computed

| Source | Where | Used for |
|-|-|-|
| **Fixed ticks/frame** `[0x824B4C40]` (20 = 600/30) | static init 0x823AB278; rewritten by ApplyFrameRate 0x820A19F0 | **all gameplay**: world tick, AI, anim, physics (in-house, no Havok/PhysX strings) |
| Scaled ticks `[0x824FA83C]` | SetTimeScale 0x82167DC8 | the world tick's actual dt (slow-mo) |
| QPC → 600 Hz delta, 0x820A2C40 / 0x820A2CF8 (global timer 0x8244DDA8, pause refcount 0x8244DDB4) | uses secs-per-tick double 0x8243E4B0 set at 0x823AAD30 | **only the FMV/cinematic loop** 0x8225D958 (loop at 0x8225DBD0 via 0x82106EF8), which feeds real elapsed ticks to updates. So cutscenes follow wall-clock time. |
| QPC spin-waits 0x821672B0 | callers 0x821760F8 … 0x821CFE38 | minimum display time for save/load/UI messages, not frame pacing |
| QPC 1 s gate in 0x8225F3A8 | 0x8225F6C4 | **correction (see qol-flow.md b): this is the in-engine cinematic skip**, a fast-forward loop: runs world ticks with audio muted (0x824110A0=0) and presents a loading frame once per second |
| `mftb` | D3D (0x82275E4C...), 0x822BE/0x822BF (audio library) | not game logic |

`KeQueryPerformanceCounter` is not imported. QPC is the CRT wrapper at 0x822684E0, which reads `mftb`.
QPF is 0x82268500. `KeQuerySystemTime` is imported but never called.

Physics, animation and AI have **no separate tick paths** that I found. They all run inside the world tick with
the same tick delta, so it is one fixed step. Their internal use of the delta (1/600 conversions, 63 xrefs to
0x82000984) was not audited function by function.

### Float constants requested
- `1/30` f32 at 0x820055B0. Users:
  - 0x820FEFE8, an asset deserializer: for legacy data versions (<2) it converts **30 fps frame counts to ticks**
    (`frames * 1/30 * 600`). Content timelines are therefore stored in ticks, which is rate-independent.
  - 0x82285010, inside D3D.
- `1/60` f32 at 0x82003A80 is used by an expression evaluator (0x82196E88, script math op) and two others.
  `60.0` double at 0x8200CF30 is used by the same evaluator. Neither is frame timing.
- `30.0` f32 at 0x820173E8 (9 xrefs) and 0x82020808 (17 xrefs): mostly struct-field false positives in library code
  (0x822A-0x822B, likely audio/WMV) and the UI region (0x822E-0x822F). None is in the gameplay tick.
- `0.0333667` (=1001/30000) double at 0x82001E50 and `0.0166834` at 0x82001E58 are the two frame periods
  that ApplyFrameRate selects between.

## 4. The built-in 60 Hz mode

**ApplyFrameRate: 0x820A19F0(settings)**. This is vtable slot 6 (+0x18) of the settings class: vtables
0x82005BC4 (base) and 0x82006708 (derived).

```
if (settings->field_10 == 1) { [0x824B4C40] = 600/60 = 10;  [0x824114A8] = 0.0166834 (1/59.94) }
else                         { [0x824B4C40] = 600/30 = 20;  [0x824114A8] = 0.0333667 (1/29.97) }
```

- **Where it is called:** only from the settings deserializer, 0x82127540 (vtable slot 5), at 0x82127CC0
  after the fields are read.
- **The global:** the settings object lives in global `0x8244DD9C`, constructed at 0x821272D0 with field_10 defaulting to 0.
- **The disc file:** the serializer 0x820EE0A8 (format version 0x1A) writes fields 0x08, 0x0C, **0x10**, 0x14 … in order.
  This matches the block at offset 0x17C of `game/disc/Configurations/0000000100000001.cfg`. The neighbouring
  values line up (0x1400000 at +0x1C, for example). The dword that corresponds to field_10, at file offset
  **0x188, is 0**. So retail runs in 30 Hz mode.
- **No other readers:** besides CreateDevice (interval) and ApplyFrameRate (ticks), nothing reads field_10. I checked
  all 46 xrefs of 0x8244DD9C. The switch is clean.

## 5. Things that could break at 60

These were checked and look safe, because they are tick- or wall-clock-based:
- **Frame counter** 0x82411678, 14 readers: used as a "once per frame" stamp (compare with a stored stamp, LRU age).
  It never measures time.
- **Present clock** 0x8244EA14: advances by the frame period in ticks, so it is correct in both modes. The
  material/time selector 0x8210EA48 picks either this clock or game time 0x8244E9F0. Both are in ticks.
- **Cutscenes/FMV** use the QPC 600 Hz timer, so they are wall-clock synced. FMV is WMV (`Movies/*.wmv`) and the port
  decodes it host-side anyway.
- **Legacy asset frame counts** are converted to ticks at load (0x820FEEC0).
- **Hard-coded 20-tick derivatives:** static initializers compute 600/30 into 0x8244E9E0, and from it 0x824B7BA8,
  0x8244E234, 0x82451C7C and 0x8244EA10 (0x823AC7E8-0x823AC8B0). They are **not** updated by ApplyFrameRate.
  No reader outside the initializers turned up, so they look dead. Re-verify at runtime with a watchpoint.

These are the real risks:
1. **Per-frame logic that ignores dt.** Examples: `x += (target-x)*k` smoothing, per-frame velocity damping,
   counters in frames. These would run twice as fast. The engine appears to be written in ticks throughout
   (600 Hz base, ticks passed explicitly), but the functions under the world tick have not been audited.
   Camera smoothing, weapon spread/recoil recovery, AI timers and particles are the usual suspects.
2. **Slow-mo rounding.** At 60 Hz, `round(10*s)` has half the resolution of `round(20*s)`. For example, s=0.25 gives
   3 ticks (+20%) instead of 5. If the game uses fine time scales, replace the rounding with an accumulator.
3. **Unshipped path.** The 60 Hz mode exists and is wired up, but it was probably a dev or option setting that
   never shipped enabled. Expect some content tuned only at 30.
4. **Init order.** CreateDevice reads field_10 once. If the settings are deserialized after device creation
   (not verified), the interval stays at 2 even when the tick switch is on. The result would be half speed at 30
   fps, so patch both halves independently (below).
5. **No frame skipping.** At 60, a frame over 16.7 ms makes the game slow down. That's fine on PC, but don't let
   the host present path stall the guest thread.

## 6. Recommendation

**Option A (recommended): turn on the built-in mode.** Effort: about a day to implement and smoke-test, then about 1-2 weeks
of play-through QA across all levels for per-frame bugs.
- Mid-hook or REX_HOOK the entry of 0x820A19F0 and force `settings->field_10 = 1` behind a port config flag.
  Alternatively, write `[0x824B4C40]=10` and `[0x824114A8]=1/60` directly after it runs and at boot,
  because the static init sets 20.
- Force the present interval to 1 independently. Either patch the computed value at 0x8214ED60/0x8214ED68 to
  store 1, or set `dev+0x351C = 1` after CreateDevice. With host vsync or `gpu.frame_limit`, IMMEDIATE (0x80000000)
  plus a host limiter is also an option. Keep `gpu.vblank_rate` at 60.
- [0x824FA83C] is refreshed by SetTimeScale(1.0) at every level start (0x8225FB78). Once the mode is set at boot,
  no extra hook is needed.
- Keep a 30 fps toggle for A/B comparison during QA.

**High refresh (stretch goal).** 600 ticks/s divides evenly for 60, 75, 100, 120 and 150 Hz but not 144 or 165.
120 Hz means tpf=5, interval 0 and a host limiter. Rates that don't divide would need an alternating 4/5 tick
accumulator, which adds judder. Slow-mo resolution also gets worse (`round(5*s)`). Don't attempt this before 60 is solid.

**Option B (fixed 30 Hz + render interpolation): not recommended.** Rendering is interleaved with the world tick on one
thread (renderer begin/end wraps 0x8225E028), and no transform history exists. This would take weeks to months
(snapshotting every renderable, camera and skinned pose) and is only worth it if Option A turns up widespread
per-frame bugs.

**Option C (hook dt): not applicable as such.** No measured dt exists to hook. Writing tpf each frame from a
host clock amounts to Option A with variable ticks: it gives variable rate at the cost of integer-tick quantisation.

## 7. Suggested runtime verification (once the recomp boots)
1. Breakpoint 0x820A19F0: confirm field_10 == 0 on retail, and check whether it runs before or after 0x8214EC00.
2. Watch 0x824B4C40, 0x824FA83C and 0x8244E9F0 per frame. gameTime should advance 20 per frame at 30 and 10 per frame at 60.
3. Data watchpoints on the dead 20-tick globals (0x8244E9E0, 0x824B7BA8, 0x8244E234, 0x82451C7C, 0x8244EA10) to prove nothing reads them.
4. Side-by-side capture at 30 and 60, comparing: walk speed, jump arc, reload/ROF timing, enemy fire cadence,
   camera smoothing, particle lifetimes, slow-mo sections, cutscene/audio sync, UI animations.

## 8. Implementation (2026-12-07)

Option A is implemented in `port/src`, behind a port setting.

### Setting
- `eatlead.fps` = `60` (default) or `30` (retail), declared in `port/src/eatlead_settings.h` (`EatleadSettings`, scope `eatlead`).
  It is `kLockedInGame` because the engine reads it once, at settings load and device creation.
  Set it with `--eatlead.fps=30` on the command line, `REX_EATLEAD_FPS=30`, or `[eatlead] fps = 30` in `eatlead.toml`.
- `eatlead.log_frame_stats` = `false` (default). When on, the game logs one line about once a second:
  `eatlead: stats ticks/frame N scaled N interval N fps N frame_ms N`.
- `port/src/main.cpp`: `EatleadApp::OnConfigure` registers the settings, and `OnInit` hands `GetGraphics()` to the hooks for `GetFrameStats()`.

### Hooks (`port/src/eatlead_hooks.cpp`)
1. **`REX_HOOK_RAW(sub_820A19F0)` (ApplyFrameRate).** Writes `settings->field_10` = 1 (60) or 0 (30) into the game's own settings
   object, then runs the original. The engine then sets ticks/frame and the frame period itself, and CreateDevice
   reads the same field when it picks the interval, so the engine stays self-consistent. No globals are poked.
2. **`REX_MIDASM_AT(EatleadPresentInterval, 0x8214ED68, before, r11)`.** Pins the PresentationInterval that render
   init stores into the present params (1 for 60, 2 for 30). With hook 1 alone the game already computes the same value,
   so this only removes the dependence on init order.
3. **`REX_HOOK_RAW(sub_820E3DC0)` (Present).** Runs the original, then writes the optional stats line. It reads the device from
   `[0x8244DF70]` and the interval from `dev+0x351C`.
- Gotcha: guest pointers go through the same address rule as the generated `REX_RAW_ADDR`
  (`+0x1000` at 0xE0000000 and above only when `REX_PHYSICAL_OFFSET_IN_CODE`). The settings object lives at
  0xFFCA22AC (the guest stack) at that point. Adding the offset unconditionally made the first version write to the
  wrong place: the field was "set", but ticks stayed at 20.

### Runtime facts confirmed (Linux, headless, `gpu.driver=null`)
- ApplyFrameRate runs twice at boot on the same object (both before 0x8214EC00). **Settings load before CreateDevice**, which resolves risk 4 in section 5.
- Retail `field_10` is 0 (the first call logs `0 -> 1`), which confirms the disc config reading in section 4.

| Mode | ApplyFrameRate result | Device interval (`dev+0x351C`) | Scaled ticks `[0x824FA83C]` | Measured fps (GetFrameStats) |
|-|-|-|-|-|
| `eatlead.fps=60` | ticks/frame **10**, period 0.0166834 | **1** | 10 | **59-61** steady once past the intro FMVs (16.66-16.68 ms) |
| `eatlead.fps=30` | ticks/frame **20**, period 0.0333667 | **2** | 20 | **29-31** for the whole run |
| no flag (default) | ticks/frame 10 | 1 | - | (12 s smoke run) |

- During the intro FMVs, the 60 mode presents at about 32-38 fps instead of 30. The FMV loop is QPC-paced, so this is the
  movie loop presenting whenever a frame is ready, not a speed change. Movie start times relative to boot match in
  both modes to within about 1%: Legal at +0.99 s / +1.19 s, D3 at +6.97 / +7.23, VCS/VE at +12.14 / +12.46, Dolby at
  +29.99 / +30.53. So the FMVs play at the same wall-clock speed.
- `E gpu indirect buffer failed to execute a packet` at the very end of each run is the SIGINT shutdown. It is also
  in the pre-change baseline logs (`port/run/logs`).
- Logs: `port/run/logs-fps60`, `port/run/logs-fps30` (stats), `port/run/logs-dbg60`, `port/run/logs-dbg30` (debug level, movie timing).

### Not verified yet
- **Gameplay at 60.** Headless runs only reach the front end and attract loop. The QA list in section 5 (per-frame logic that
  ignores dt, slow-mo rounding, content tuned only at 30) still applies, and needs a controller in a real level, A/B with `--eatlead.fps=30`.
- The "dead" 20-tick globals (section 5) have not had watchpoints yet.

### Windows build (Dan's PC)
- `port/src` (`eatlead_hooks.cpp`, `eatlead_settings.h`, `main.cpp`) was copied to `D:\matt-hazard\port\src`.
- It was built with `D:\matt-hazard\tmp\build-fps.ps1` (-j12) into a **separate build dir**, `D:\matt-hazard\port\out\build\win-amd64-fps`.
  The game was running from `out\build\win-amd64\Release` (PID 8220), so its locked exe and DLLs were left untouched.
  The game was not killed or relaunched.
- Result: configure and build exit 0, 0 warnings. Codegen re-ran with the mid hook in place.
  The new exe is `D:\matt-hazard\port\out\build\win-amd64-fps\Release\eatlead.exe` (16.7 MB), with the SDK DLLs next to it.
  Logs: `D:\matt-hazard\tmp\port-fps-{configure,build}.log`.
- The Windows build has **not been run yet**.
- To test it, use the same args as `notes/windows.md` but this exe and working dir, plus `--eatlead.log_frame_stats=true`
  (and `--eatlead.fps=30` for the A/B). `launch.ps1` and the `matt-hazard-launch` task still point at the old build dir.

### Windows run 1 (2026-12-07 18:10, Dan's desktop, eatlead.fps=60)
- Launched via the `matt-hazard-launch` task (now `launch.ps1 -Fps 60` on the win-amd64-fps build). The log is `notes/logs/win-eatlead_003.log`.
- ApplyFrameRate gave 0 -> 1, ticks/frame 10, period 0.0166834. Interval 1 -> 1.
- Stats from 18:10:05 to 18:11:19: ticks/frame 10, scaled 10 and interval 1 on every line. fps was 59-61 (one 58) once past the
  intro movies. There were no ticks or interval changes.
- The game shut down normally at 18:11:19 (title terminate notification, no fault), 76 s after launch, on the
  front end. It was a window close, not a crash. The `indirect buffer failed` errors after that are the known shutdown noise.
- fps timeline: 18:10:05-18:10:36 is the intro movies at 32-38 fps (the movie loop, same as Linux). 18:10:37-38 shows 53-54 (the hand-over to the
  front end). After that it's 58-61. **One hitch:** at 18:10:45 fps was 49, and that stats line came 1.16 s after the previous one, so there was a stall
  of about 150 ms on the guest thread as the title screen came up. The cause isn't known yet; pipeline compilation is the first guess.
  If it recurs at the same point on the next run with a warm `run\cache`, it isn't compilation.

## 9. Script frame counts (QTE speed), 2026-12-11

Playtest report: the boss button-prompt fights (QTEs) run a bit fast at 60 fps.

### Cause
- The engine is tick-based and right at 60 (sections 3 and 5). The game's **scripts** are not always: they turn
  seconds into update counts with a script constant, **`UPDATES_PER_SEC` = 30.0**, defined in
  `Games/0000000100000001.gam` (the first gcConstant reference to it, at file offset 0xD93847, carries the name and the
  value 30.0 at 0xD938B4). At 60 fps a script runs every update, so each "N seconds" countdown built with it
  ends after N/2 seconds.
- **Who uses it, and which way.** There are 26 references in the game's data: 25 in the `.gam` and one in each
  level map (`Maps/*.map`, the level's copy of `MGR_MusicFade`; no other data file has one). They use the constant
  two opposite ways (notes/review-qte-speed.md has the decoded expressions; owner paths below are the runtime ones,
  from the census):
  - **Seconds to updates (14): need the real rate.** "N seconds" = `N * UPS` updates, or a step per update =
    `amount / UPS`. At 60 fps with the disc's 30 they run out in half the time.
    - **Boss fights:** `DG_BossMelee.Main.Group_FPrompt` `x * UPS` (0x25C3643), the boss melee UI's hit tracker meter.
    - **Slow motion:** `MGR_GameTime.EaseIn`, `.Running`, `.EaseOut` `x * UPS` (0x24831BF, 0x2484B33, 0x2485D07), the
      manager behind `GAME_SetTimeScale(scale, duration, ease in, ease out)`. Its own comment: "Calc num ease-in/out
      steps (update frames) ... Normally, this would just use a StateTimer, instead of a frame counter". The melee
      script has "death slow mo!" next to its call.
    - The HUD hit arc and heartbeat (`CalcHeartbeatOpacity`, two `60 * UPS`, 0xD93847, 0xD93A5F), health regen
      (`CHAR__Base.CalcHealthRegenPerTick` `(/) / UPS`, 0xFB819F), the upgrade meter (`CHAR__Base`
      `UpgradeTimeLimit * UPS`, 0xFC3CC3), an explosive's fuse (`OBJ__Base.CountdownToFading`, `int(UPS)`,
      0x1F4CAE7), material fades (`FX_ModMaterialVar` `x / UPS`, 0xEC10A3), the code orb (`FX_CodeOrb.Moving`
      `20 / UPS`, 0xEAB103), music fades (`MGR_MusicFade.Ready` `x * UPS`, each level map) and aim assist
      rates (`MGR_Camera.UpdateAimAssist` `x / UPS` and `(x * y) / UPS`, 0x2524983, 0x2524C5B).
  - **Frames to seconds (12): must keep 30.** An authored 30 Hz frame count `/ UPS` gives seconds, for a state
    timer or time-in-state that already runs on game time, so they were right at 60 fps without any fix and
    halve with the real rate:
    - Cover (`CHAR_Biped`): `CoverIdle` `4 / UPS`, `CoverLeanStart` `6 / UPS` ("TODO: this should be a key event on
      the anim!"), `CoverLeanIdle` `5 / UPS` ("blend must complete before allowing a lean stop"), `CoverAtEdge`
      `4 / UPS`, `0 / UPS` and `Cover_EdgeArriveLeanDelay_frames / UPS` (the "10-frame delay"), `CoverMove2m`
      `6 / UPS` ("start timer to begin move") and `19 / UPS` ("start lerp"); 0x1D4227B to 0x1DBA8A7.
    - Aim assist: `MGR_Camera.UpdateAimAssist` `timeInState == 6 / UPS` ("don't do aim assist if player has been
      deadstick longer than the run / walk -> idle blend time", 0x2527DFF). With 60 this would also compare a float
      the console never compared (review R2).
    - Camera: all three of `MGR_Camera.Reorient`'s (0x250421F, 0x25048B7, 0x2504D1B). Decoded:
      `L1_1 = int(remap(|angle|) * UPS)`, `turnRate = int(angle) / (L1_1 / UPS)`, `stateTimer = (L1_1 + 3) / UPS`.
      `L1_1` is a function-local frame count that nothing counts down; it only goes back into seconds, so with 30 in
      all three the function is the console's at any frame rate. The first fix round gave the first two 60, which at
      60 fps made the state last 2t + 0.1 s instead of t + 0.1 s (notes/review-qte-speed-2.md F1). They must agree,
      and the unit test checks that they do.
- **How it is read.** gcConstant (class id 0x9E, vtable 0x8200C478) holds a handle at +8. Its Evaluate (slot 13,
  0x82190F68, no `.pdata` entry) looks the handle up in the object table 0x82420300 (checks the object's +0x44)
  and returns the definition's f32 at +0x58. The definition is a named object: name inline at +0x08, a 64-bit name
  hash at +0x30 (`66aa275a2a4b4b36` for this one, the same bytes as in the `.gam` reference).
- **Expression nodes** (from their factories, registered with `sub_8209A6D8(.., class id, .., factory)`): every
  script node has its vtable at +0 and its owner (parent node) at +4. Binary op (class 0x6F, factory 0x821BC910,
  20 bytes, vtable 0x8200C2A8): operator at +0x08 (0/1 and/or, 2-7 `== != < <= > >=`, 8 `+`, 9 `-`, 0xA `*`,
  0xB `/`, 0xC min, 0xD max), at +0x0C a pointer to its two operand pointers (length at -4), +0x10 points back at
  the node. Float literal (class 0x72, factory 0x821749A8, 12 bytes, vtable 0x82009FE8): f32 at +0x08. gcConstant's
  factory is 0x821BCE90.

### Fix (`port/src/eatlead_script_rate.cpp`, allow-list in `eatlead_script_rate_logic.h`)
- `REX_HOOK_RAW(sub_82190F68)`: after the original, if the definition's name is `UPDATES_PER_SEC`, identify the
  reference: its **owner path** (the named script objects above it, e.g. `MGR_GameTime.Running`) and its
  **expression** (the binary op it is an operand of, with the other operand: a literal's value, a constant's name,
  `(op)` for a nested op, `x` otherwise: `6 / UPS`, `x * UPS`, `(+) / UPS`; `f(UPS)` under anything else). Only a
  reference on the allow-list (`kAllowList`: owner = the last components of its path, and its expression; 13
  entries for the 14 seconds-to-updates references) gets 600 / ticks-per-frame: 60 at 60 fps, 30 at 30 fps (retail
  unchanged). **Anything else keeps the disc's value**: the 12 frames-to-seconds uses, and any reference the list
  doesn't know (fail-safe). The game data is not touched. The identity is cached per reference object, dropped at
  each map load and whenever the object's owner or handle changes.
- **Names in the owner path** are read from the object's 0x24-byte name field (+0x08) and taken only when the field
  holds a clean identifier (`[A-Za-z0-9_$]`, NUL-terminated inside the field, the rest zero, as the data has it;
  `CleanName`). The first version took any printable run, and on Windows a node in the level map's owner chain had a
  pointer at +0x08 whose bytes read `XQ(`, so the path became `...MGR_MusicFade.Ready.XQ(` and missed the allow-list
  (it failed safe, at 30). Map objects sit in the lower heap, where pointer bytes are often printable; the `.gam`'s
  at 0xF9xxxxxx were not (review-qte-speed-2.md F2). The objects' classes are not checked (no single named-object
  vtable is known).
- `eatlead_debug.script_rate_fix` (default on, debug only) turns it off for A/B and for the test's control run.
- `eatlead_debug.log_script_rate` logs the value each reference gets and why (`<path> [<expression>] reads
  UPDATES_PER_SEC = 60 (disc 30; real rate: ...)` or `keeps the disc's value: not on the allow-list`), its first 240
  reads with frame and game time, how often per second, and every time scale change (`SetTimeScale` 0x82167DC8).
  **Run a boss fight with it on** to see what the QTE reads and which slow-motion scales it sets.
- `eatlead_debug.script_rate_census` (debug only) scans guest memory at the first read and the first after each map
  change, and logs every reference with its path, expression and the value it gets, then a count (`census in
  <map>: 25 references, 13 on the allow-list, 12 keep 30`; 26 and 14 in a level). It takes about 0.1 s.
  This is how the allow-list's paths were taken, and how the headless suite checks references no route reaches.

### Measured (Linux headless, `script_rate_suite.sh`, 2026-12-11, first version: every reference got the rate)
In level 1's opening cutscene a material fade (`FX_ModMaterialVar`) reads the constant once per update, and
`log_script_rate` logs each read with the game time. The suite reports updates / UPDATES_PER_SEC per second of game
time over the fade. Updates per game second is the frame rate, so this is fps / the value given (review R3): 1.0 says
the script gets the real rate, which the value check already shows. It is a wiring check; it does not time a
countdown, and cannot see the frames-to-seconds uses (the suite's census checks do, below).

| Run | fps | UPDATES_PER_SEC the script gets | fade updates | game time | wall time | script s per game s |
|-|-|-|-|-|-|-|
| T | 30 | 30 | 28 | 933 ms | 889 ms | **1.00** |
| S | 60 | 60 | 58 | 967 ms | 955 ms | **1.00** |
| O (fix off) | 60 | 30 | 58 | 967 ms | 1075 ms | **2.00** |

- The fade's own length follows game time (58 updates with the fix on or off); only its per-update step uses the
  constant, so without the fix it reaches its end value in half the time. A first version of the test timed the fade's
  length and could not see the bug; a second timed reads per wall-clock second, which this loaded server skewed (60 fps
  runs at about 40 fps under load). Game time is exact and load-free.
- No boss fight can be reached headless (no save past level 1, and the profile's unlocks are bit-packed), so the QTE
  itself is not measured. In level 1's opening and 3 minutes of gameplay, only `MGR_GameTime.Running` (once, at boot),
  `FX_ModMaterialVar` (every update for about a second at the cutscene's start) and
  `01_JapaneseRestaurant1.MGR_MusicFade.Ready` (once: a music fade) read the constant. Nothing set a time scale other
  than 1.0.
- The camera turn with the right stick held is the same with the fix on or off (it does not read the constant).

### Allow-list, measured on Windows (2026-12-11, D3D12, `--eatlead.pause_on_focus_loss=false`)
Runs with `log_script_rate` and `script_rate_census` on, driven by an autoplay route: new game, level 1's cutscene
skipped, both tutorials closed, then walking and pressing A until the player is in cover (the third try worked in
every run: the crates on the left of the first alley), LT twice (lean out), stick left/right.
- **Census** (first fix round, 60 and 30 fps): at boot `25 references, 15 on the allow-list, 10 keep 30`, in level 1
  `26 references, 16 on the allow-list, 10 keep 30` (on the review's Windows run, 15 and 11: the `XQ(` miss, see
  "Fix"; the second round's counts are 13/12 and 14/12, below), each one where the table in "Cause" puts it, every expression
  read (no `?`). The allow-list's owner paths were copied from this census: the first build had guessed some from the
  data (`Group_Damage`, `UpgradeTimeLimit`, `Reorient`) and kept those references at 30, which the census shows and
  the suite's count check catches.
- **What gameplay reads** at 60 fps, fixed build: `MGR_GameTime.Running` 60, `FX_ModMaterialVar` 60 (58 updates in
  967 ms of game time at 60, 28 in 933 ms at 30: 1.00, as on Linux), `MGR_MusicFade.Ready` 60, and in cover
  `CHAR_Biped.CoverAtEdge` `4 / UPS` (every update while at the edge), `Cover_EdgeArriveLeanDelay_frames / UPS`,
  `CoverLeanStart` `6 / UPS` and `CoverLeanIdle` `5 / UPS`: **all four 30**. The original PR build (500d0d8) gave
  them 60. Aim assist, camera reorient, cover moves and the boss meter were not reached (no enemies in that alley).
- **Lean timing** (game ticks from the `CoverLeanStart` read to the `CoverLeanIdle` read, two leans each): fixed 60 fps
  210 and 210, fixed 30 fps 200 and 200, PR at 60 fps 210 and 210. So with LT held 2 s the lean-out takes the same
  0.35 s in all three: the halved delays (0.2 to 0.1 s for `CoverLeanStart`) gate something this route doesn't
  time, such as how soon a lean may stop ("blend must complete before allowing a lean stop") or a quick tap. Not
  seen by eye: nobody watched these runs. A controller test of quick lean taps and edge arrivals is still worth doing.

### Second fix round, measured on Windows (2026-12-11, 60 fps, D3D12)
After review-qte-speed-2 (Reorient off the allow-list, clean names only, a `Readable` check in the census's
`ConstantDefinition`): one run on `autoplay/script_rate.txt` with the census and `log_script_rate` on, own roots and
config file, `--eatlead.pause_on_focus_loss=false`, no input from outside the game; exit 0.
- Census at boot (front end) `25 references, 13 on the allow-list, 12 keep 30` (91 ms), in level 1
  `26 references, 14 on the allow-list, 12 keep 30` (36 ms). Every reference has the path and expression of the table
  in "Cause"; no `?`, no stray component. `01_JapaneseRestaurant1.MGR_MusicFade.Ready [x * UPS]` gets 60 (the first
  round's `...Ready.XQ(` miss is gone), and all three `MGR_Camera.Reorient` references get 30.
- Live reads: `MGR_GameTime.Running` 60, `FX_ModMaterialVar` 60, `01_JapaneseRestaurant1.MGR_MusicFade.Ready` 60.
- The script's last step (`wait_for skippable_gate`) timed out on Windows, as in the review's run; the census and
  reads above come before it. On Windows the suite's "reached every step" check would fail on that step alone.

### Not fixed (reported)
1. **Slow-motion rounding.** `SetTimeScale` does `scaled = round(ticks/frame * s)`. At 60 fps a scale is rounded to
   0.1 instead of 0.05: `MGR_GameTime`'s minimum, 0.05, becomes 1 tick of 10 (0.1), so the slowest slow motion runs
   twice as fast as on the console; 0.25 becomes 0.3 and 0.15 becomes 0.2. Fixing it needs frames that advance 0
   ticks (an accumulator), which the console never had and which a script dividing by the frame time would not
   survive, so it is left alone until a boss fight shows which scales QTEs use (`log_script_rate`).
2. **Literal per-frame logic in scripts** that does not use the constant, so it still runs per update:
   `PeripheralChanceCheck` (0x40E3F53, AI peripheral vision: "Max chance = 1 in 30 - assuming function is called
   every frame", so enemies notice the player from the side about twice as fast), `_o_FramesUntilReplan` and
   `_o_FramesUntillMakeplan` (AI replanning cadence, mostly a cost), `FramesTillCleanup` (cover points),
   "Reset TimerCount so we can spawn the shot on 2nd frame" (weapon firing, one frame), `MGR_GameTime`'s
   "0 = one frame" duration. Changing these means patching script data; none is clearly safe without play.
3. Anything in the boss scripts that counts updates with a literal (the prompt `Lifetime`, `HitsToFill`,
   `TotalPctToDrain`) rather than through the constant is not covered. `log_script_rate` in a boss fight and a
   side-by-side with `--eatlead.fps=30` will show it.
