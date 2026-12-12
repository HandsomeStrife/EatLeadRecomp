# Keyboard + mouse mode: design (2026-12-07)

Investigation and design only. Nothing in `port/` was changed. This comes from a static read of `recomp/image.bin`
(capstone, my own lis/addi xref scan, function bounds from `eatlead_register.cpp`), the generated C++,
the disc data (`Games/0000000100000001.gam`, `Games/eng/*.loc`, read only) and the ReXGlue v0.13.1 source.
Addresses are guest virtual addresses. **[V]** means verified in disassembly. **[P]** means probable and
needs a runtime check (listed in section 9).

## TL;DR

- **ReXGlue already ships a keyboard+mouse-to-pad driver** (`hid.mnk_mode`), with rebinding (`hid.keybind_*`),
  relative mouse (`SetPointerMode(kLocked)` → `SDL_SetWindowRelativeMouseMode`), raw accumulated deltas
  (`IInputSystem::TakeMotion()`), and an F4 settings overlay with key capture. It works for buttons and movement
  as it is. Its mouse-look (`hid.mnk_mouse`) adds `dx*200*sens` to the right stick on every poll. That is the
  "mouse as a stick" approach this design avoids.
- **The game's input stack is clean and small.** It polls XInput once per frame, converts the pad into a per-pad
  table of 0x18-byte "input elements" (0x824BACD0 + pad*0x844), and everything above that (native UI and the
  script VM) reads elements by index. Holds and repeats are timed in 600 Hz ticks, so input timing is already
  frame-rate independent.
- **Camera turn speed, response curve, acceleration and aim assist are all in game script** (`.gam` visual-script
  data), not in native code: `GetInputHeading/Pitch`, `Input_AdjustAnalogRamp` (editable curve
  `Controller_Camera_Ramp`), `HandleHPAcceleration` (`Camera_AccelStartMag/AccelTime/AimAccelMax`),
  `UpdateAimAssist` / `GetAimAssistValue` (`AimAssistHeadingScale/PitchScale/Clamp`), and `CalcHeading/CalcPitch`,
  which adds input, aim assist and recoil. There is no native "stick→yaw" function to hook. Raw mouse aim therefore
  means either writing the camera state directly or overriding those script functions' results.
- **Recommended plan:** (1) do key/button/movement injection ourselves at the game's XInput wrapper, using
  SDK binding sets for config. (2) Ship an immediate "float-stick" mouse path (exact, dt-normalised, no
  u8 quantisation) as the fallback. (3) Then do true raw aim: mouse delta in degrees goes straight into
  the camera heading/pitch, with stick input zeroed and aim assist forced off. Before (3), spend about a day of
  runtime instrumentation to confirm which camera field the script treats as the baseline.
  (4) Swap prompt glyphs at the `{sprite:N}` rich-text tag, switching automatically on the last-used device.
- **Effort:** about 2.5-3.5 weeks in total, of which the playable MVP (bindings + movement + fallback mouse
  aim + keyboard menus) is about 1 week. The biggest unknown is the camera-baseline question (section 4.3).

## 1. Runtime side: what ReXGlue v0.13.1 already gives us

Paths are relative to `tools/rexglue-sdk`. A Sonnet subagent surveyed these and I spot-checked the
key ones (`keyboard_mouse_pad.cpp`, `input_system.h`, `input_keys.h`, `hooks.md`).

| Feature | Where | Notes |
|-|-|-|
| KBM → virtual pad on user 0 | `src/hid/keyboard_mouse_pad.cpp`, `hid.mnk_mode` | 25 `hid.keybind_*` string settings (chords, comma lists, mouse buttons `LMB/RMB/MMB/X1/X2`). Triggers are digital (0/255). Sticks from keys are ±32767 per axis, not normalised. Neutral when the window is unfocused. Not Windows-only (SDL events). |
| Mouse → right stick | same, `hid.mnk_mouse`, `hid.mnk_sensitivity` | `rx += dx*sens*200` per `GetDeviceState`. Per poll, not shaped or time-scaled, and quantised to the game's u8. **Not used by this design.** |
| Raw mouse | `IInputSystem::TakeMotion()/PeekMotion()` (`include/rex/hid/input_system.h:156-161`), `TakeWheel()` (166) | Deltas accumulate while focused, captured, and pointer lock wanted (`hid.mnk_mouse`, or `SetPointerMode(kLocked)`). Atomics, so any thread can call it. |
| Relative mode / capture | `SetPointerMode(kFree/kHidden/kLocked)` (173) → `SDL_SetWindowRelativeMouseMode` + `SDL_CaptureMouse`, with a warp fallback (`src/ui/sdl3/sdl3_ui_driver.cpp:613-646`) | Forced to `kFree` while an overlay holds input or the window is unfocused. Re-applied on refocus. |
| Event intercept | `GetUI().AddEventListener(IUIEventListener&)`, `InputEvent{...; bool handled}` (`include/rex/input_keys.h:417-459`) | Listeners run on the UI (main) thread, before ImGui and the input system. Use this to track "last device used". |
| Rebinding storage + UI | `IInputSystem::CreateBindingSet(span<BindingConfig>, "scope")->Register(REX_SETTINGS())`, `CreateKeyCapture` | Creates `scope.name` string settings in the TOML config (`{app.root}/eatlead.toml`) that show in the F4 overlay with key capture. "Save to config" writes them back. **This is the port config file for bindings.** |
| Keystrokes | `XamInputGetKeystroke(Ex)` | The game does not import these (its XAM input imports are GetCapabilities/GetState/SetState only), so they are irrelevant. |
| Idle pad | `src/hid/idle_pad.cpp` | User 0 always looks connected, so a KBM-only player gets past "connect a controller". |
| Hooks | `REX_HOOK_RAW`, `REX_DETOUR`, `REX_MIDASM_HOOK/AT` (`docs/site/pages/codegen/hooks.md`), as already used in `port/src/eatlead_hooks.cpp` | Hook sources must be in `[project].hook_sources`, built as an OBJECT library, and must not be wrapped in `#if`. |

**Gaps in the SDK for us:** no mouse wheel to pad, no "walk" modifier, no diagonal normalisation, and
mouse-look only as stick emulation. I checked that `IInputSystem` "cannot inject gamepad state" (docs). Injection goes through a hook.

## 2. Game side: the input pipeline [V]

```
per frame (gameplay pre-tick 0x8225F2D0, FMV loop 0x8225D958, UI loops 0x82245C10..0x82245FF8, 0x82179860)
  InputTick 0x821116B0(ticks, enable, r5)
    [0x824B4BF4] += ticks                   ; input clock in 600 Hz ticks
    InputUpdate 0x820EEE20(ticks, enable, r5)
      PollAllPads 0x820AE700                ; XInputGetState(i) via wrapper 0x82268C50 into 0x8244BC28+i*0x30+0x18
      per pad i (table T = 0x824BACD0 + i*0x844):
        copy T to stack (prev), clear values
        PadToElements 0x820AE748(i)         ; XINPUT_STATE -> raw u8 per element
        sticks:  ElementUpdate 0x820B97E0(axis) -> Deadzone 0x820B9750, magnitude clamp(1), atan2 angle
        buttons: ElementUpdate 0x820B97E0(button) -> edges, hold time, autorepeat
        if [0x8244DD93]: StickPointer 0x820B9A48 (dormant RS-driven screen pointer, see 7.3)
        idle timer T+0x830, vibration 0x820E1678
    0x820EF398, 0x820B9CF0                  ; other per-tick input work (not traced)
```

- **Connection poll:** 0x820E1578 loops over 4 pads. Its per-pad record is 0x30 bytes at 0x8244BC28: `+0x14` connected,
  `+0x15` just connected, `+0x16` just disconnected, `+0x18` XINPUT_STATE, `+0x28` has-vibration, `+0x2A/+0x2C` motor speeds.
- **The game's XInput wrappers:** `0x82268C50` = `XInputGetState(user, state)` (tail-calls the `XamInputGetState` import
  0x823B39EC with flags=1), `0x82268C48` = GetCapabilities, `0x82268C60` = SetState. **0x82268C50 is the single
  injection point for buttons, sticks and triggers**: two callers (0x820E15A0 connection poll, 0x820AE728 state poll).

### 2.1 Input element table (0x824BACD0 + pad*0x844, 0x56 elements of 0x18 bytes) [V]

Element layout: `+0 f32 value` (axes -1..1, buttons 0..1), `+4 u8 raw`, `+5 pressed edge (or autorepeat)`,
`+6 released edge`, `+7 double-press flag`, `+8 repeat fired`, `+0xC i32 held ticks`, `+0x10 press time`, `+0x14 repeat time`.
Per-pad trailer: `+0x810` last pressed element, `+0x814` connected, `+0x815` connection changed, `+0x818/+0x81C` timers,
`+0x828` pointer accumulator, `+0x830` idle ticks, `+0x834` vibration level.

| idx | source | idx | source |
|-|-|-|-|
| 0 | LX | 14 | A |
| 1 | RX | 15 | B |
| 2 | LY | 16 | X |
| 3 | RY | 17 | Y |
| 4 | L3 (LEFT_THUMB) | 18, 19 | always 0 |
| 5 | R3 | 20 | START |
| 6 | DPAD_UP | 21 | BACK |
| 7 | DPAD_DOWN | 22-25 | derived stick flags (0x820B9B10) |
| 8 | DPAD_LEFT | 26 / 27 | L / R stick magnitude (clamped to 1) |
| 9 | DPAD_RIGHT | 28 / 29 | L / R stick angle |
| 10 | LB | 30 | menu accept = A |
| 11 | LT (analog) | 31 | menu back = B or BACK |
| 12 | RB | 32, 33 | copies of START |
| 13 | RT (analog) | 34 / 35 | copies of LB / LT (menu page, autorepeat) |
| | | 36-39 | menu left/right/up/down = dpad or LS past 0x60/0xA0 (autorepeat) |
| | | 40 | A or START |
| | | 41 | any button 4-21 |
| | | 78, 79 | dormant pointer X/Y (section 7.3) |

The stick-pair descriptor table at 0x82411508 is `{x, y, mag, angle, flagA, flagB}` = `{0,2,26,28,22,23}` and `{1,3,27,29,24,25}`.
The button ranges table at 0x82411550 is `[4..21]`, `[30..33]`, `[34..39] (autorepeat)`, `[40..41]`.

### 2.2 Deadzone and curve [V]

`Deadzone 0x820B9750(raw u8, dz u8)`: per axis, `v = (raw-128 ∓ dz) / (127-dz)`, clamped to [-1, 1]. `dz` is
`settings+0x68` (settings object at `[0x8244DD9C]`). Button/trigger threshold is `settings+0x69`. That is the whole native
shaping: a linear axial deadzone with rescale and a radial magnitude clamp. **The response curve and acceleration are in script**
(section 3).

### 2.3 How the game reads elements [V]

- **Script:** `gcValInput::GetFloat` = **0x8224CA70** (vtable 0x8200F5B0, slot +0x34). Fields: `+8` pad source
  (0 = active player pad `[0x82419364]`, 4/5 = via player table `[0x82419360]` stride 0x44 `+0x20`, ...), `+0xC` query,
  `+0x10` element. It calls **InputQuery 0x8216E468(pad, query, elem)**: 0 pressed (+5), 1 value (+0), 2 released (+6),
  3 double (+7), 4 last-pressed==elem, 5 held seconds (+0xC × 1/600), 6 idle seconds, 7 connected, 8 conn-changed,
  9 pad index, 10 set vibration timer, 11 0x820AEB40, 12 +0x816, 14 0x821678D0. A pad of -1 goes through
  0x8216E6A8, which sums over all 4 pads.
- **Native callers of the any-pad query 0x8216E6A8:** 0x821C8488 (11 calls, UI navigation), 0x82239AC0 (gameplay pre-tick,
  probably pause), 0x8225D958 (FMV skip), 0x8225F3A8 (warm-up), 0x82172770, 0x8217EF80, 0x82233748.
- **The player's action mapping is in script:** `Input_GunFire`, `Input_GunReload`, `Input_Zoom`, `Input_ZoomThreshold`,
  `Input_FireThreshold`, `Input_Cover`, `Input_CoverExit`, `Input_CoverMove`, `Input_CoverToCover`, `Input_CoverWantsToMove`,
  `Input_Crouch`, `Input_Roll`, `Input_SprintMove`, `Input_Sprint_OptionAnyDir`, `Input_UseSO`, `Input_ToggleFacing`,
  `Input_SelectPrimaryWeapon/SecondaryWeapon/OrToggleCurrentWeapon/NoWeapon/HandGrenade_o`, `Input_ShowUpgradeMenu`,
  `Input_MoveSpeed`, `Input_MoveHeading`, `Input_CamHeading`, `Input_CamPitch`, `Input_CamMagnitude`, `Input_CamReorient`,
  `Input_PeekTimeThreshold`. We don't need to change them: keys map to **pad buttons**, and the script keeps its own logic.

## 3. Camera and aim: what the script does (from the `.gam` names and comments)

The player camera "brain" script (around string offset 455440 of `strings Games/0000000100000001.gam`) contains:

- `GetInputHeading(speedScale)` / `GetInputPitch` → `Input_CamHeading` / `Input_CamPitch`: "Returns the heading amount
  the camera should turn in. Note this is *not* modified by magnitude." Both include "Handle ramp-up at full magnitude".
- `Input_AdjustAnalogRamp(v)`: "Editable curve" `Controller_Camera_Ramp`, from [-1, 1] to [-1, 1].
- `HandleHPAcceleration(mag)`: `Camera_AccelStartMag`, `Camera_AccelTime`, `Camera_DecelTime`, `Camera_AimAccelMax`,
  plus vars `AimMagnitudeAccelHeading/Pitch` and `AimMagnitudeDecelHeading/Pitch`. This is time-based turn acceleration once the stick is
  at full deflection.
- Constant sets `ConstCamera` / `TimeCamera`: `HeadingSpeedScale`, `PitchSpeedScale`, `ZoomedHeadingSpeedScale`,
  `ZoomedPitchSpeedScale`, `Camera_ZoomSpeedScale`, `AimAssistMinWindowWidth/Height`, `AimAssistHeadingScale`,
  `AimAssistPitchScale`, `AimAssistClamp`.
- `CalcHeading(headingInput)` / `CalcPitch(pitchInput)`: "Calculate pre-recoil Heading as a baseline", then "Add in input, aim
  assist, and permanent and temp recoil shift", plus the cover-normal rotation. `UpdateAimAssist(h, p)` has a dev comment:
  "return early to test gameplay w/o aim-assist (also, to squeeze a bit of performance for build) - KM 9/18/08".
  `GetAimAssistValue` applies "friction" proportional to max turn speed, and pull is proportional to the change in view angle to the target.
  There is also: "don't do aim assist if player has been deadstick longer than the run/walk→idle blend time".
- Options: `CameraSpeed` ("Aim Speed" in the options menu; `CameraSensitivity` is a different, unused profile value,
  notes/options-merge.md) and `CameraInvertPitch` ("Invert Aim Pitch"). Both are PC Settings rows now
  (`eatlead_game.aim_speed`, `eatlead_game.invert_aim`), and one invert covers the mouse too.
- Units are **degrees** (comments mention heading ranges of [-90, 90] and 180/-180 wraparound).
- The bullet comes from the camera ("There is about a 3 degree difference between AimHeading and camera heading, and since
  the bullet comes from the camera..."). **Rotating the camera is the same as aiming.**

### 3.1 Native camera state [V offsets, P names]

`gcValCameraVariable` (vtable 0x82013BA8): get **0x822597E0**, set **0x822599C8**. The camera object is `[0x824FA410]+0x10`
(main) or `+0x49F0`, through 0x822505B8. The current state is `cam + cam->[+0x20]*0x240 - 0x210`, a stack of 0x240-byte states.
Variable enum to state offset (read/write): 3→+0x70, 4→+0x74, 5→+0x78, 6→+0x190, 7→+0x194, 9→+0x110, 10→+0x114,
11→+0xB0, 12→+0xDC, 16→+0xE4, 17→+0x98, 18→+0x138, ... Read-only: 0-2 = camera position vector, 13-15 = +0x60/+0x64/+0x68.
~~[P] 3/4/5 = Heading/Pitch/Roll at state+0x70/+0x74/+0x78~~ **Wrong, see 3.2.** Writing +0x70 moves the camera
*around* Matt (an orbit/position angle), not the aim.

### 3.2 Phase 0 result (2026-12-07, runtime, Dan's PC) [V]

- Every gameplay frame the camera script **reads** camera vars **26 / 27** (state **+0x100 / +0x104**, current heading /
  pitch in degrees) and **writes** vars **9 / 10** (state **+0x110 / +0x114**, wanted heading / pitch). Both pairs hold the
  same values after the frame. Vars 3/4/5 (+0x70..) are never touched by the player camera.
- **Heading grows to the left** (mouse right lowers it) and wraps at ±180. Pitch grows upward.
- One-frame write test (F8/F9 add 5° to +0x100/+0x110 or +0x104/+0x114 at InputTick): the view turns exactly as if the
  stick had turned it, **and it stays**. So the script takes its baseline from the camera state: **Tier B works by writing
  the camera state before the script runs** (at InputTick 0x821116B0). Recoil, cover rotation and the script's pitch clamp
  still run on top, because the script still runs `CalcHeading` with zero stick input.
- Stick aim (Tier A) measured gain at sensitivity 3 × 0.022 / turn rate 240: about 0.01°/count after the script's curve.
- Aim assist: in the first sessions no `ConstCamera.AimAssist*` constant was read through `gcValEntityConstant` at all
  (other ConstCamera constants were: HeadingSpeedScale, PitchSpeedScale, ZoomScale, Zoomed*SpeedScale). Either no target
  came into the assist window or the shipped `UpdateAimAssist` takes its early return. The zeroing hook stays in place;
  `assist_zeroed` in the debug log counts any hits.
- Controller Layout (screenshot `notes/screens/kbm-controller-layout.png`): LS move, L3 crouch in cover, LB sprint, LT zoom,
  RT fire, RB reload, Y point to cover, B change cover / adjacent cover / vault, A enter/exit cover / move around cover,
  X interact (also picks up / swaps guns, and melee: melee kills are smart objects used through `Input_UseSO`),
  START pause, R3 aim/camera side, d-pad cycle weapon (two directions) and fire / ice upgrades.

## 4. Mouse aim design

Principle: **a mouse delta is a displacement, not a rate.** Apply the whole accumulated delta once per game frame, with no
`×dt`. That is frame-rate independent at 30, 60 or anything else by construction, and the 600 Hz tick
(`notes/60fps.md`) never enters the maths. The one place ticks matter is the fallback, which has to convert a displacement into
a stick rate (4.2).

Sampling point: the start of **InputTick 0x821116B0** (once per game frame, on the guest thread). Call
`input->TakeMotion()` there and stash `{dx, dy}` for this frame. The SDK accumulator is atomic, so no deltas are dropped between frames.

`yaw_deg = dx * kbm.sensitivity * 0.022 * zoomScale`, `pitch_deg = dy * ... * (invert ? -1 : 1)`. The 0.022 deg/count
is the common PC default, so sensitivities carry over from other games. `zoomScale` is `kbm.zoom_sensitivity` (default: the
ratio of zoomed to unzoomed FOV, read from the camera state or the zoom level the script sets via `SetZoom`). Respect the
game's own invert option (`CameraInvertPitch`). The game's "Aim Speed" (`CameraSpeed`) stays pad-only.

### 4.1 Tier B (target): direct camera rotation

1. In KBM mode, stop the mouse from reaching RX/RY (it never does in this design; the right stick stays 0 unless a pad moves it).
   With zero stick, ramp, acceleration and stick-driven aim assist produce nothing.
2. After the camera script has run for the frame, but before the view is built, add `yaw/pitch` to the camera's heading/pitch
   and clamp pitch to the script's limits. The candidates are state+0x70/+0x74 [P]. The best hook is the native camera update that consumes
   those fields, which still needs to be identified at runtime (4.3). If the script keeps its own baseline instead (for example the
   `AimHeading` / pre-recoil heading vars), write the delta into that variable through the engine's variable lookup instead.
3. **Aim assist off:** zero `AimAssistHeadingScale`, `AimAssistPitchScale` and `AimAssistClamp` in the `ConstCamera` constant set
   when KBM is active, and restore them on switching back to the pad. This kills both "pull" and "friction". It is needed
   because the deadstick rule still allows assist while moving with WASD. Alternatively, force `UpdateAimAssist` to take its
   dev early-return (4.4). Auto-aim on bullets: none found by name. The only aim-assist code found is camera-side.
4. Recoil, cover-normal rotation and turret limits keep working, because the script still runs `CalcHeading` with an input of 0.

### 4.2 Tier A (fallback, ship first): exact float stick

After `InputUpdate 0x820EEE20` returns (wrap it with `REX_HOOK_RAW`), overwrite pad 0's element 1/3 float values (and 27
magnitude, 29 angle) with `v = clamp(delta_deg / (maxTurnDegPerSec * ticks/600), -1, 1)`. `ticks` is r3 of InputTick, so
this is correct at 30 and 60 fps. Floats avoid the u8 quantisation that `hid.mnk_mouse` suffers. This still goes through the
script ramp curve and acceleration, so it feels like a fast stick, not a mouse. Use it only as a fallback and as the bring-up
path while Tier B is verified. `maxTurnDegPerSec` comes from the script constants (read at runtime) or a tuned port setting.

### 4.3 Open question that decides Tier B's hook

Does `CalcHeading` take its baseline from the native camera state (then writing +0x70 between frames persists) or from its
own script variable (then it must be written there)? Resolve it in Phase 0 by:
- logging state+0x70/+0x74 every frame while turning with a pad: confirm they track the view in degrees;
- writing +5° into +0x70 for one frame from a debug key: check whether the view keeps the offset or snaps back;
- dumping the camera script with the engine's own pretty-printers. Every script op has a ToString vfunc (for example
  0x821EB0A0 prints `Input.%s( ... )`), so walking the `GetInputHeading`, `CalcHeading`, `UpdateAimAssist` and
  `HandleHPAcceleration` function bodies to the log gives readable script source without writing a `.gam` parser.

### 4.5 Stuck-aim bug in the first raw build (fixed)

The first raw-aim build had a pitch limiter that learned the game's pitch limits from the script pulling the pitch back
two frames running. The camera script nudges pitch in normal play too, so it "learned" limits such as an upper limit of
-13.8 deg, then kept them alive while the player pushed into them: the log showed 4177 counts of upward mouse with the
pitch unchanged. It cleared once the push stopped or zoom moved the pitch, which is the "stuck, then fixed itself" Dan
saw. The limiter is gone. Raw aim adds each frame's turn to the game's current heading/pitch (never a heading of its own),
so the script's clamps apply after the write; the only port-side stop is +/-89 deg. The pointer stayed locked throughout
(not a capture problem). Debug aids kept: a log line whenever the game undoes a raw turn, camera-state switches, and F10
(with debug_log) dumps the last 120 frames of deltas and angles.

### 4.6 Zoom transitions (fixed by carrying the turn)

F10 dumps of zoom in/out: the camera pushes a second state (+0x240) for about 11 frames, pops it, and then blends for
about half a second toward a target of its own, pulling the view back roughly 60% of the way each frame. Raw turns made
then were mostly eaten (the short "stick" going into and out of aim). `TransitionCarry` (eatlead_kbm_logic.h) opens a
window on a camera-state switch or a zoom toggle and, each frame, adds back what the game took from the last write,
capped at what was written; the window closes after three frames in which the game keeps the write (or 1.5 s). Outside
these windows nothing is carried, so the game's pitch clamp (+/-50 deg normally, -86 in one context) still wins. Not
found yet: where the blend keeps its target. Camera vars 0/1 (the camera object's orientation at cam+0x10/+0x14) are
read much more often while zoomed and are the first candidate if the carry is not enough.

### 4.4 Tier C (alternative): script-function override

Intercept the evaluation of the script functions `GetInputHeading/GetInputPitch` (return the mouse delta),
`HandleHPAcceleration` (return 1) and `UpdateAimAssist` (return early) by function identity (cache the gcFunction object
pointer after a name match on first call). This is the most faithful option (all of `CalcHeading`'s other terms stay), but the
`gcDoFunction` call path was not traced. Pick it over Tier B only if Phase 0 shows the function-call dispatch is a clean
single hook.

## 5. Keys, buttons and movement

**Injection point: `REX_HOOK_RAW(sub_82268C50)`** (the game's `XInputGetState` wrapper). Call the original, then if the
user is 0 and KBM is active, OR the keyboard-derived buttons into `wButtons`, max the triggers, and replace LX/LY with WASD when any
movement key is held. Keep `hid.mnk_mode=false` so the state the original returns is **pure pad**. That makes "pad used last"
detection exact, and nothing else (connection poll, menu derivation, vibration) needs touching. Everything derived (elements
30-41, menu autorepeat, hold timing) follows automatically.

- **Movement:** WASD gives a unit vector (normalised diagonals) × 32767 × `walk ? kbm.walk_scale : 1`. The game blends
  walk and run animations off stick magnitude (`WalkRun_*`, `Input_MoveSpeed`, `Character_NormalMoveSpeed`), and full tilt is
  always run, so a **Walk** key (hold, default Left Alt) scaling to about 0.45 is the only threshold that matters. Cover moves and
  peeks ("press toward the edge", "push toward up") use direction only, so digital input is fine. W+D unnormalised would
  still work, because the game clamps magnitude to 1 (element 26), but normalise anyway for a correct angle.
- **Wheel:** `TakeWheel()` once per frame. A notch becomes a 2-frame pulse on the weapon-cycle pad button (a pulse, so the
  game sees a press edge). Optionally wheel up/down map to primary/secondary weapon select.
- **Bindings:** `IInputSystem::CreateBindingSet(..., "eatlead_kbm")` registered in `OnConfigure` creates `[eatlead_kbm]`
  string settings in `eatlead.toml` that can be edited in F4 with key capture. Each binding names a game action. The table
  below maps actions to the pad button that triggers them.

### 5.1 Default bindings

The action list is from the game's own "Controller Layout" strings (`DG_ControllerLayout`). **The pad-button column must be
read off the in-game Controller Layout screen (one screenshot from Dan) before coding.** I found the mapping is in script
data and did not decode it, so it is deliberately left unfilled rather than guessed.

| Action (game label) | Default key | Pad button |
|-|-|-|
| Move | W A S D | LS |
| Walk (port addition) | Left Alt (hold) | LS × 0.45 |
| Aim / camera | Mouse | (direct, section 4) |
| Fire | LMB | ? (RT expected) |
| Zoom | RMB (hold) | ? (LT expected) |
| Reload | R | ? |
| Enter/Exit Cover | Space | ? |
| Change Cover / Sprint To Cover | Space while in cover (same pad button as the game) | ? |
| Sprint | Left Shift | ? |
| Vault Over Cover | Space (game context) | ? |
| Melee Attack | V / MMB | ? |
| Hand Grenade | G | ? |
| Cycle Weapon | Q / wheel | ? |
| Activate Fire Upgrade | F | ? |
| Crouch in Cover (L3) | C / Left Ctrl | L3 |
| Camera Position / shoulder swap (R3) | Tab | R3 |
| Pause | Esc | START |
| Back / objectives | Backspace | BACK |
| Menu accept / back | Enter, Space / Esc, Backspace | A / B (elements 30/31) |
| Menu navigate | Arrows, WASD | D-pad (elements 36-39) |

Where two actions share one pad button in the original, they must share one key. Bindings are per action, but
conflicts are checked per pad button (`BindingConfig::conflict_mask/shares_with`).

## 6. Device switching

- **KBM activity:** an `IUIEventListener` on the UI thread notes any key-down, mouse-button-down, wheel, or motion above
  a few counts (not raw jitter), and stores `last_kbm = now`.
- **Pad activity:** inside the 0x82268C50 hook, compare the pure pad state against the previous one (button change, trigger above 0x1E,
  or stick outside 0.25), and store `last_pad = now`.
- `kbm_active = last_kbm > last_pad`, with hysteresis: the device used last takes over once the other has been quiet for
  250 ms. Input inside that window is remembered and the switch happens when the window runs out (`DeviceSwitch::Settle`, every
  frame and on every prompt check). A first version only switched on the input itself, so one key straight after a pad press was
  dropped and the pad kept the game until the next key (notes/bugs.md "Intermittent: prompts suite run R"). Exposed as one
  atomic read by the camera hook, the glyph hook and the pointer-lock logic.
- **Pointer lock:** `SetPointerMode(kLocked)` when `kbm_active` and in gameplay (not in a menu or pause, see 7.2), otherwise `kFree` with
  the cursor hidden after `ui.cursor_timeout`. The SDK already frees it for overlays and focus loss.
- **No controller (fix/kbm-title-enter, 2026-12-10):** auto mode used to start on the pad, so a player with no controller saw
  START on the title until their first key press. Every frame `BuildFrame` now asks the SDK whether any user holds a real
  pad (`GetPadInfo` for users 0-3; it skips the SDK's idle pad, which makes user 0 always look connected, and its own keyboard pad)
  and passes the answer to `DeviceSwitch::OnPadPresence`. With none, keyboard and mouse take over at once, at start-up and when the
  last controller is unplugged (counted as keyboard input then, so `Settle` does not hand the game straight back to a pad that was
  used in the last 250 ms). Plugging one in changes nothing until it is used. Before the first check the pad stays the default.
  Pad input still switches with the usual hysteresis when no controller is seen (autoplay's presses and the walk's own presses
  are pad input). Logged: "no controller connected" / "a controller is connected" (only what was seen: in `mode = pad`
  keys do nothing either way). `eatlead_kbm.debug_fake_pad`
  makes headless runs (which have no controller) behave as with one. Not yet checked on Windows with a real pad.
- Settings: `eatlead_kbm.mode = auto | kbm | pad` (default auto).

### 6.1 Enter on the title screen

The title ("Press START", the front end's `DG_Splash`) takes only START; A does nothing there (checked headless: the title
holds the game paused, A changes nothing, START unpauses it and shows `DG_MainMenu`). Esc is START, but a keyboard player
presses Enter, and Enter was already bound to A (`eatlead_keys.a = Space,Return`, menu accept). So that binding is the
conflict, and it is harmless here: **on the title, the keys bound to A press START instead** (`TitleStart`). Everywhere else
Enter stays A, so it confirms in the menus as before.
- Title up = the last dialog shown was `DG_Splash` (the glyph code's dialog classifier, `glyphs::SplashShown`) and the game is
  paused. Hide ops do not name their dialog, so the pause is what ends it: START unpauses the front end.
  The name must match whole (`ShowsTitleSplash`): the demo's `DG_Splash_Marketing` is in the disc's data too (PR #31 review T2).
  Off the title Enter stays A on paused screens as well: prompts suite run M presses it on the pause menu (review T1).
- The choice is made on the key press and held until release: a key that pressed START keeps pressing START while the main menu
  comes up, so it never reaches the menu as an A press on its first item; a key already held when the title comes up stays A.
- **Rebinding:** it follows the A binding, not the Enter key. A player who moves Enter to another action keeps that action on the
  title (their A keys start the game instead); a player who adds keys to A gets them on the title too. Space starts the game as
  well by default. The pad's A is untouched. Logged once per press: "title screen: the A keys press START".

## 7. UI: glyphs and menus

### 7.1 How prompts pick glyphs [V mechanism, P exact roles]

- Text uses inline rich-text tags (UTF-16 BE in `Games/<lang>/*.loc`): `{number:N}`, `{string:N}`, **`{sprite:N}`**,
  `{nbsp}`, `{color:rgb(...)}`. Examples: "To rotate around cover, hold {sprite:0} in the direction you want to move, and then
  press {sprite:1}." The text contains **no button identity**. Script binds sprite slot N to a UI sprite asset with
  `gcDoUISetTextSprite` (`.SetTextSprite(`). Its execute slot is **0x8224C6B0** [P] (vtable 0x8200F0A8 +0x34, registered by
  0x821F2958).
- Tag tokenizer: **0x820A1D70** (tag names at 0x82419210 → UTF-16 strings 0x82001EA4..; returns 1 number, 2 string, 3 sprite,
  4 nbsp, 5 color). Its consumers, which handle tag 3, are **0x820EE6D0** and **0x821108D8**, the layout and draw passes [P].
- Glyphs are therefore **sprite/texture assets**, not font glyphs. The Controller Layout screen uses its own texture
  (`UI_ControllerLayout_Button360`).

### 7.2 Glyph swap plan

1. **Phase 0:** log every `SetTextSprite` (sprite object, slot, asset name) over the tutorials and HUD prompts to build the
   table "sprite asset → pad button". There are only ~20 Xbox glyph assets.
2. **MVP, text keycaps:** when `kbm_active`, have the tag-3 path in 0x820EE6D0/0x821108D8 emit a text keycap instead of
   the sprite (for example `[E]` in the prompt colour, with the key name from the current binding through `FormatKeyChord`). No new assets are
   needed, and it follows rebinding automatically. Measure and draw must agree, so hook both, or substitute once at the
   point where the sprite pointer for slot N is fetched.
3. **Polish:** real keycap and mouse icons. Generate textures host-side and either (a) substitute the guest texture's data
   when a button-glyph sprite is bound, or (b) draw them in a host overlay at the sprite's screen rect. Both need more
   runtime RE (texture formats in the `.rgn`). Disc files are never modified. Any replacement lives in the port's own folder.
4. The Controller Layout screen is one static Xbox texture. In KBM mode, show an F4-style ImGui "Keyboard & Mouse controls"
   page instead (from the binding set), or overlay the labels.

Switching is live: the next frame reads `kbm_active`. Prompts that are cached as built text update the next time they
are built. The worst case is a prompt showing the old device until it is re-shown, which is acceptable.

### 7.2b What was built instead (phase 4, 2026-12-07)

Static RE replaced the per-tag plan above with something simpler that covers every prompt at once:

- **All button prompts draw from one 256x256 texture, `UI_Buttons_X360`** (texture record `ui_x360buttons`, inline in
  `Games/0000000100000001.gam`). 22 sprite records point into it (`UI_Button1..4`, `UI_ButtonBack/Confirm`,
  `UI_ButtonStart1/2`, `UI_ButtonL1/L2/L3`, `R1/R2/R3`, `LStick/RStick`, `Dpad*`), each with a pixel size and a UV rect
  (the rect table is in `eatlead_glyph_sheet.h`). No map has another button sheet; `UI_ButtonBorder_*` is menu frame art.
- **Texture format:** 32-bit, Xenos 2D tiled, texel bytes **B, A, R, G**; mips 256 / 128 / 64 / 32 at +0 / +0x40000 /
  +0x50000 / +0x54000, packed tail at +0x55000, block 0x56000 bytes, starting 0x60 after the record name.
- **Runtime (`eatlead_glyphs.cpp`):** the texture is found through the game's own asset table (`0x82420300`,
  `u32[0x10000]` indexed by id & 0xFFFF, the object's name inline at +8): the object `ui_x360buttons` holds the texture
  fetch constant (at +0x94 on the PC: `82000002 F7BBB086 001FE0FF ...`, i.e. tiled, 8:8:8:8 with an 8in32 swap, base
  `0xF7BBB000` in the 0xE0000000 view, 256x256, mips at base + 0x40000). The fetch constant is read again once a second,
  so a level load that moves the texture is followed. The original is taken from memory the first time it is seen
  (nothing is read from the disc: the disc copy is stored in a different byte layout from the one in memory, which is
  why a first version that searched memory for the disc bytes never matched). Texels in memory are A, B, G, R bytes.
  A copy is written only when it holds exactly the game's sheet or exactly what we last wrote (`Classify`/`ShouldWrite`,
  tested), re-checked (first and last 4 KB) right before the write. Writes go through `GuestMemory::CopyTo`, so the
  GPU's write watch re-uploads the texture (seen working on the PC).
- **The keyboard and mouse sheet (`eatlead_glyph_sheet.cpp`)** is drawn at runtime on a worker thread from the live
  bindings (`kbm::CurrentGlyphSet`, rebuilt when they change): keycaps (light face, dark outline, depth skirt, gloss), a
  mouse with the bound button lit for LMB/RMB/MMB, a wheel arrow for wheel bindings, one "WASD" cap for the left stick, a
  mouse with arrows for the right stick, two caps for the d-pad pair sprites. Labels use stb_truetype (the copy in the
  SDK's ImGui) with a system bold sans font loaded at runtime (`eatlead_kbm.prompt_font`, default Segoe UI / Arial / DejaVu
  Bold), or a built-in 5x7 pixel font. A pad binding with no key keeps its pad glyph.
- **Switching:** follows the KBM device switch (`PromptsWantKbm`); `eatlead_kbm.prompt_icons=false` keeps pad prompts.
- **Controller Layout screen:** a single pad picture, so it gets a keyboard and mouse controls panel (ImGui, no inputs,
  a system font) over the picture while it is shown in KBM mode. The screen is recognised by hooking
  `gcDoUIShowDialog::Execute` 0x82259630 (vtable 0x820137A0) and reading each op's own debug text (vtable slot 0x60):
  `<Initiator>.Show( DG_ControllerLayout`. Hide ops print no dialog name (`<Initiator>.Hide(`), so the panel closes on
  B / BACK / START as the game sees them (keys merged) or on the next Show of another dialog. The panel dialog exists
  only while shown. Reached in game through Pause > Options > Controller Layout (9th item).
- **PC test (2026-12-08, autoplay):** tutorial cards and HUD hints show WASD, the mouse, SPACE and R in KBM mode and the
  pad's glyphs after a pad press, and keys again after a checkpoint restart; menu prompts show [SPACE] Select and
  [WASD] Adjust; the Controller Layout's own "Cover Actions" list shows E / SPACE / Q; the panel is drawn when the screen
  opens and closes on BACK. The panel itself is an overlay, so the harness's screenshots (the game's frontbuffer) do not
  show it; its drawing is confirmed by its log line.
- Tests: `port/tests/glyph_sheet_test.cpp` (tiling, byte order, mips, tail kept, labels, sheet drawing, write guard),
  run by `port/tests/run_unit_tests.sh` (`glyph_sheet_test --preview` writes a preview of the sheet).

### 7.2c 2x sheet (feature/kbm-prompts, 2026-12-08)

The 7.2b sheet was drawn at 256x256 into the game's own texture, so at 2x render scale our glyphs were scaled up as
softly as the pad's. Now:

- **A sheet of our own at 512x512** (`kHiResSize`), drawn at that size (strokes and gaps scaled with it, labels
  rasterised at the full size), in guest **physical** memory the port allocates once (`GuestMemory::Allocate`,
  `GuestHeap::kPhysical`, 0x155000 bytes) and never frees, since the fetch constant may point at it. Layout: tiled base
  level (0x100000), then from the mip address the 256 / 128 / 64 / 32 levels at +0 / +0x40000 / +0x50000 / +0x54000;
  no packed tail (the fetch constant stops at level 4). Texel bytes as the game's (A, B, G, R), so its format,
  8in32 endian and ZYXW swizzle still apply. Sprites left as the pad's are the game's art scaled up (bilinear).
- **The switch is the fetch constant, not the texels:** in keyboard and mouse mode the six dwords in the asset object
  (`ui_x360buttons` + 0x94) are rewritten to `HiResFetch(game, our base)`: base, pitch 512, size 511x511, mip address
  base + 0x100000, mip_max_level 4, packed_mips off; format, endian, swizzle, filters and the rest kept. For the pad the
  game's six dwords go back. The game's texture is never written. The guard (`ClassifyHeader`): the dwords are only
  rewritten when they hold exactly the game's (a valid 256x256 sheet fetch) or exactly ours; anything else drops the
  location until the next lookup (once a second). Sprite UVs are normalised, so the game's sprite rects land on the 2x
  sheet unchanged (seen on the PC).
- **Bindings:** the sheet is rebuilt off-thread whenever `kbm::CurrentGlyphSet()` changes (checked every tick) and
  written into our texture; the GPU's write watch re-uploads it.
- **Debug:** `eatlead_kbm.debug_dump_prompts=<folder>` writes each built sheet, decoded back from the texture bytes, as
  a PNG; with `debug_log` the drawn glyph set and each fetch constant switch are logged.
- A second `ui_x360buttons` object (asset 00A2) exists briefly during boot; the lookup moves to asset 0111 within a
  second (both on Linux and the PC).
- **Tests:** `glyph_sheet_test` (512 tiling and mips, texel order, `HiResFetch` fields, `IsGameSheetFetch`, the header
  guard, a 2x sprite has under 70% of the soft edge texels of a 1x one scaled up, labels at 2x; mutation-checked: 1x
  scaled up, a guard that accepts anything, a wrong mip address, a sheet check without width / height / format all go
  red). `port/tests/headless/prompts_suite.sh` (K R O, 13 checks, Linux headless with the autoplay harness: key ->
  ours, pad -> the game's, key -> ours; rebound A=G and forward=I drawn; `prompt_icons=false` touches nothing;
  removing the switch back to the pad's sheet goes red).
- **PC (2026-12-08):** the pause menu and the restart prompt show [E] Resume / [SPACE] Select from the 512 sheet with
  the right sprites (`eatlead_kbm.mode=kbm`). The desktop was at the Windows lock screen, so the game window could not
  take focus (keys ignored, as designed) and a desktop capture would show the lock screen. The harness's screenshot is
  the guest frontbuffer at 1280x720, so the 2x sharpness itself still wants a look at the presented frame on an
  unlocked desktop.

### 7.3 Menus

- **Keyboard:** works through the pad layer with no extra code. Arrows/WASD go to the d-pad (menu elements 36-39, with the
  game's own autorepeat), Enter/Space to A (30/40), Esc/Backspace to B/BACK (31), Q/E to LB/RB for tabs (34/35 copies). UI code is
  0x821C8488 (any-pad queries).
- **Escape in the front end (fix/kbm-menu-back, 2026-12-10):** the plan above put Esc on B. As shipped, Esc is START
  (`eatlead_keys.start`) and B is E. So Esc did nothing on the front end's Options screen (Dan, v0.1.0-playtest.1), where pad B goes back.
  - `FrontEndBack` (`eatlead_kbm_logic.h`) now turns the START keys into B while the front-end map is loaded, unless the title screen is
    up (START starts there) or a movie plays (START skips it, e.g. Attract).
  - On a level's map Esc stays START: it pauses, and in a cutscene Esc, then Q skips.
  - Like `TitleStart`, the choice is made when the key goes down, so a held Esc never changes meaning halfway.
  - The PC Settings panel takes START, B and Escape as back alike, so it is unaffected. The launcher (and its Preparing shaders screen)
    is a separate program that does not run this layer.
  - Log: `eatlead_kbm: front end: the START keys press B (back)`, once per press.
  - Tests: unit `TestFrontEndBack`. Prompts suite run X (`autoplay/prompts_back.txt`): Esc on the title, Esc on Options, New Game, then
    Esc and Q in level 1's cutscene.
  - Mutations, all caught:
    - no remap (the bug): 6 checks fail
    - remap on levels too: 3 fail, including "in the level Escape is never B" and the Q skip
    - remap on the title too: 6 fail
  - Not covered headless: the movie exception. Attract only starts after about a minute idle on the main menu.
- **Mouse in menus (stretch):** the input layer already has a **dormant pointer mode**. When the flag `[0x8244DD93]` is set
  (script op 0x8224B208, cleared by 0x820EEDE0), `0x820B9A48` integrates the right stick into a screen-space pointer
  (T+0x7C8/T+0x7E0 in pixels from the centre, elements 78/79, moved flag T+0x822). Its consumers were not traced.
  If a menu or minigame uses it, feeding it absolute mouse coordinates gives mouse support there for free. General
  click-to-select menus would need hit-testing against UI element rects, which means more UI RE. Defer this. Keyboard menus plus
  mouse buttons mapped (LMB = accept, RMB = back) when the pointer is free covers most of the value.

## 8. Hook list

| What | Address | Kind | Notes |
|-|-|-|-|
| KBM button/movement injection, pad-activity detection | 0x82268C50 `XInputGetState` wrapper | `REX_HOOK_RAW`, post | at wrapper entry r3 = user, r4 = guest XINPUT_STATE* (the wrapper moves it to r5 and sets flags r4=1 before the import). Save r4 before calling the original. |
| Per-frame mouse/wheel sample | 0x821116B0 InputTick | `REX_HOOK_RAW`, pre | r3 = ticks this frame |
| Tier A float stick | 0x820EEE20 InputUpdate | `REX_HOOK_RAW`, post | write T[1], T[3], T[27], T[29] for pad 0 |
| Tier B camera delta | camera state +0x70/+0x74 [P] | after camera script, hook TBD in Phase 0 | |
| Aim-assist off | `ConstCamera` constants | runtime constant lookup | or Tier C override |
| Glyph substitution | 0x820EE6D0, 0x821108D8 (tag 3), 0x8224C6B0 SetTextSprite | `REX_HOOK_RAW` / midasm | Phase 0 logging first |
| Device switching | `IUIEventListener` + 0x82268C50 hook | host | |
| Settings / bindings | `eatlead_settings.h` + `CreateBindingSet("eatlead_kbm")` | host | new keys: `mode`, `sensitivity`, `zoom_sensitivity`, `invert` (default: follow game), `walk_scale`, `raw_aim` (B/A), `aim_assist` (off) |

Put the code in a new `port/src/eatlead_kbm.cpp` (same helpers and style as `eatlead_hooks.cpp`) so it doesn't collide with
the 60fps work in `eatlead_hooks.cpp`. Pass `IInputSystem*` in the way `SetGraphics` is passed.

## 9. Phase 0: runtime verification (about 1-2 days, needs the Windows build)

1. Log `0x82268C50` calls. Confirm user 0 is polled once per frame (plus the connection poll) and the state lands at 0x8244BC40.
2. Confirm the per-frame order: InputTick 0x821116B0 runs before the camera script within 0x8225F2D0 or the world tick.
3. Camera: log state+0x70/+0x74/+0x78 while turning with a pad, then run the one-frame +5° write test (4.3). Identify the native
   function that turns heading/pitch into the view (watchpoint on +0x70 reads after the script writes).
4. Dump the camera script functions with the engine printers (4.3). That gives the curve, accel, speed constants and the
   aim-assist entry points, and settles Tier B vs Tier C.
5. Read the Controller Layout screen to fill section 5.1's pad-button column.
6. Log `SetTextSprite` across the first level and the tutorials to build the glyph table.
7. Confirm `TakeMotion()` delivers deltas with `hid.mnk_mode=false` and `SetPointerMode(kLocked)` (the SDK's lock-wanted
   logic includes `requested_mode == kLocked`).

## 10. Effort

| Phase | Work | Estimate |
|-|-|-|
| 0 | Instrumentation and the answers above | 1-2 days |
| 1 | Injection hook, WASD/walk/wheel, binding set + config, device switching, pointer lock | 2-3 days |
| 2 | Tier A float-stick aim (playable KBM build) | 1 day |
| 3 | Tier B (or C) raw aim + aim-assist off + zoom/invert + 30/60 fps feel check | 3-5 days |
| 4 | Text-keycap glyphs + KBM controls page | 3-4 days |
| 5 (stretch) | Texture keycap icons; mouse pointer in menus | 1-2 weeks |

Phases 0-4 come to about 2.5-3.5 weeks. A playable MVP (phases 0-2) takes about a week.

## 11. Risks

- **Camera baseline (biggest).** If the script owns the heading in its own variable and recomputes from it, Tier B needs the
  engine's variable lookup or Tier C. Either is doable, but they are the parts not yet traced.
- **Script-side assumptions about the stick.** Some states may read RX/RY directly for gestures (`Input_CamReorient`,
  melee-cam "only while the user is dead stick", cover "pushing toward" logic). With mouse aim the right stick is always
  dead, which helps here: melee cam and "deadstick" behaviours trigger as they would with a hands-off pad. Turrets and sniper zoom
  have camera limits ("TODO: smooth out camera movement around limits"). Tier B must clamp to them or they will fight.
- **Aim-assist constants are shared.** Zeroing them must be undone when switching back to the pad, or pad players lose assist.
  Restore them on every switch, not only at startup.
- **Glyph substitution.** If measure and draw disagree on width, prompts get misaligned. Substitute at one point.
- **Pause and focus.** The SDK zeroes KBM while unfocused, and the lock is released for overlays. Make sure an Esc that opens the game's pause
  menu also frees the pointer (detect the paused state, or simply free it whenever no gameplay camera update ran this frame).
- **60 fps interaction.** None by design for Tier B (displacement per frame). Tier A uses `ticks/600` from InputTick, so it
  stays right if `notes/60fps.md`'s tick change lands. Don't mix in `[0x824FA83C]` (time-scaled ticks): mouse aim must
  not slow down in bullet time. Use real ticks, or for Tier B nothing.
- **Two-player / user index.** KBM is user 0 only. The game polls all 4 pads. Leave users 1-3 untouched.
- **SDK KBM driver.** Keep `hid.mnk_mode=false` in the shipped config. If someone enables it, the SDK will also feed the keyboard
  as a pad and double-apply. Detect it and warn in the log.

## 12. Review fixes (notes/review-kbm.md, 2026-12-07)

- **B1, raw aim only in gameplay:** the camera variable getter hook counts reads of the main camera's current heading
  (var 26, camera source type 0/1); the camera script does that every gameplay frame. Raw aim writes only on a frame
  after such a read (`GameplayCameraGate`, `ShouldWriteCamera`, tested), and a refused frame's motion is dropped (with
  `debug_log`, a line says so). The state block is also checked committed and writable first. The pointer is locked
  only within 0.5 s of gameplay, so menus, the pause screen and movies have a free pointer and send no motion at all.
- **B2:** raw aim ignores the game's Invert Aim Pitch (it bypasses the stick input the option inverts); the
  `invert_y` text now says so. Reading the game's option is open (its storage is not located).
- **B3:** the zoom carry treats "the game held the angle exactly still while undoing the write" as a clamp and
  carries nothing, so no turn banks against the pitch limit; tests for that and for the 1.5 s window under a
  constant pull (K4).
- **B4:** the aim-assist and Controller Layout op caches are valid only while the op's first 0x48 bytes are
  unchanged, so a reused op is classified again.
- **B5:** the first and last 4 KB of a sheet copy are re-checked right before the write; no scan while prompts stay on
  the pad and nothing of ours is in memory.
- **B6:** a stick moving more than a tenth between polls counts as pad use (gentle pad aim takes the game back).
- **B7:** the stick aim text says faster movement is clipped; the pointer lock now follows §6 (gameplay only).
- **Merge of feature/autoplay:** KBM's key injection is now a filter on the shared pad chain (`eatlead_pad.cpp`)
  instead of its own hook on 0x82268C50; the autoplay filter runs first so scripted pad input counts as a pad.
