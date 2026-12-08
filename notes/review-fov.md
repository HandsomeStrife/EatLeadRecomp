# Review: PR #7, feature/fov-subtitles at 3af8f3f (2026-12-07)

**Scope:** the 3 commits on top of main:
- `55a02db`: pad_inject triggers and held presses
- `f735790`: `eatlead.fov`
- `3af8f3f`: notes

**Method:**
- Read every changed line, and checked the hook against the generated code (the skips worktree's
  copy, read only).
- Traced every call site of the projection builder.
- Ran the unit tests (cutscenes, focus and FOV, all pass) and 8 mutations of my own on a scratch
  export.
- **Not run:** the headless FOV suite. **Not touched:** Dan's PC and any worktree.

## What I checked and found sound

### pad_inject (`55a02db`): skips and flow are unaffected
- `PressButtons(u16, polls)` is unchanged. It now stores into a `u32` that has the same low 16
  bits, so the skips' and the focus pause's injections behave exactly as before.
- The trigger bits (`1<<16`, `1<<17`) can only come from the debug script.
- The trigger bytes are written at `state+6/+7`. That's `b[2]`/`b[3]` from `state+4`, which is
  correct.
- Existing scripts have no `/`, so they parse as before.
- **Carried over and made worse:** a malformed script entry still throws, and now `std::stoi` can
  throw too, inside a guest hook (the N4 finding from the skips re-review). It's debug-only, but
  `from_chars` would fix both.

### The hook address and register: right
- In `sub_821729A8`'s perspective branch (`eatlead_recomp.26.cpp:8012-8017`), the code is
  `lfs f1,3516(r9)` (camera +0xDBC), then `bl 0x8210e450`.
- `loc_82172A4C` follows directly, so the `bl` is at **0x82172A48**, and a "before" hook there sees
  f1 = the FOV argument.
- Only the argument is changed. +0xDBC, the blend and every other reader keep the game's value.
- The orthographic branch (`lfs f1,3540` → `bl 0x820eb300`) is not touched.

### The zoom maths: right
- `fov' = 2·atan(tan(fov/2)·tan(S/2)/tan(30°))`. 60 maps exactly to S, and every other FOV keeps
  its tangent ratio to 60, so zoom magnification is preserved.
- Examples: 48 → 75.3 at S = 90, and 48 → 95.6 at S = 110.
- The mapping is monotonic, so ordering is kept.
- Horizontal FOV at 16:9 is the right space: the guest always renders 1280x720, and the builder
  converts with the aspect ratio.
- Linear scaling (my F6) is killed by the magnification test.

### The gating through game_state
- Scaling needs all of:
  - in a level
  - a game FOV of at most 60.01
  - **either** the player camera's variable-9 write in the last 150 ms (the flow branch's
    checked signal), **or** paused with no cutscene
- That keeps the pause menu and popups on the scaled view, and keeps a cutscene's FOV, paused or
  not.
- All 8 of my gate and mapping mutations are killed (table below), including moving the threshold
  to 59 or 75.

## Findings

**V1. Medium, PLAUSIBLE: the FOV setter rebuilds the projection through a path that isn't hooked.**
- `0x8210E450` (the projection builder) has three callers: the hooked camera update `0x821729A8`,
  `0x821726D0`, and `0x82135F38`.
- **`0x821726D0` is called by `0x821D7AC8`,** the function script op 1 uses to set the FOV (see
  the notes). It loads the same `f1 = +0xDBC` and calls the builder at its own address, which this
  hook doesn't cover.
  - It also has callers at `0x821D7B60` (op 2's sibling) and `0x821B7110`.
- **The scenario:**
  1. With `fov = 90`, op 1 runs: at level start, and at every zoom press and release, since zoom
     sets 48 and then 60 with a blend.
  2. Op 1 rebuilds the projection with the unscaled value.
  3. If anything renders before the next `0x821729A8` update, that frame shows the original 60 (or
     the blend's start) instead of 90.
  4. That would be a one-frame FOV flicker on every zoom in and out.
- **Not visible in the existing evidence:** the 2-second debug log is too coarse, and screenshots
  catch steady states only.
- **Fix:** hook the builder itself at `0x8210E450`'s entry, and scale only when the camera passed
  in is the main camera (see V2). Or hook all three call sites, with the same gate.
- **PC check:** at `fov = 90`, a per-frame log of the projection FOV, from a temporary hook at
  `0x821726D0`'s call, around a zoom press. Or a capture at 60+ fps.

**V2. Low/Medium: the gate is per frame, not per camera, and other cameras aren't covered.**
- **Scaling other cameras by mistake:**
  - The gate asks whether "the player camera ran recently". It doesn't ask whether this camera is
    the player camera.
  - Any camera object updated through `0x821729A8` in a gameplay frame, with a FOV of 60 or less,
    is scaled. That would include a scripted gameplay camera, a look-at shot, a security monitor
    or a picture-in-picture, if the game has any.
  - So is the first 150 ms of a cutscene whose shot uses a narrow lens (under 60).
  - The ">60 is someone else's" rule only catches cameras wider than gameplay.
- **Missing cameras the player is using:**
  - A gameplay section whose camera goes through `0x821726D0` or `0x82135F38` gets no slider.
    `0x82135F38` is called from `0x82143D10` and `0x8219C220`, which aren't identified.
  - On turrets or vehicles, if they use those paths, the FOV would snap back to 60.
- **Fix:**
  - Pass the camera pointer (the function's `this`) into the hook, and scale only when it is the
    main camera (`[0x824FA410]+0x10`, or the object op 1 writes).
  - Name `0x82135F38`'s users. One turret or vehicle section at `fov = 90` on the PC settles
    whether those sections need covering.

**V3. Low, PLAUSIBLE: a blend that crosses 60 jumps.**
- The ">60.01 → leave it" threshold makes the mapping discontinuous at 60.
- **Zoom is fine:** its blend stays at 60 or below.
- **But** any blend that starts above 60 and settles at 60 is shown unscaled all the way down to
  60.01, then jumps to S. For example, a cutscene's 70 handing back to gameplay through op 1 with a
  blend time.
- **At S = 90:** the view narrows from 70 toward 60, then snaps out to 90. **At S = 50:** it snaps
  in from 60 to 50.
- The notes say op 1 sets the gameplay 60 after a skip while the cutscene is still active. They
  don't say whether that call blends.
- **Fix:**
  - If the exit blends, make the map continuous over the band: for game FOVs in (60, 70], blend
    from S at 60 to the game's own value at 70.
  - Or apply the threshold only while `CutsceneActive()` or in the front end, and scale every FOV
    while the player camera owns the frame (with V2's per-camera check, that's safe).
- **PC check:** fov = 90, with per-frame logs across a cutscene end.

**V4. Info:**
- **Thread:** the hook reads `game_state` (`GameplayCameraActive`, `Paused`). Those values are
  written on the game thread, and their header says "main thread only".
  - If the camera update runs on the guest's render thread, those are unsynchronised reads of
    plain globals, including a 64-bit `time_point`.
  - It's benign on x64, but formally a data race.
  - **Fix:** make `g_last_gameplay_camera` and `g_paused` atomics. Cheap, and it future-proofs
    the other readers too.
- **Markers:** world-projected markers (grenade arrow, boss tap marker) weren't checked. They
  should follow the game's projection, but that is the same projection this hook changes, so
  check one.
- **Subtitles:** dropping them is well argued. There's no text for the voice lines in the data, so
  it would be a transcription project. That's a decision for Dan, not a code issue.

## Mutation log (scratch export, `fov_logic_test`, all restored)

| # | Mutation | Result |
|-|-|-|
| F1 | no wider-than-60 rule | KILLED |
| F2 | no level rule | KILLED |
| F3 | player camera ignored | KILLED |
| F4 | pausing during a cutscene scales | KILLED |
| F5 | paused never scales | KILLED |
| F6 | linear instead of tangent scaling | KILLED |
| F7 | threshold at 75 | KILLED |
| F8 | threshold at 59 | KILLED |

## Verdict: PR #7 - **merge after the V1 check**

- The hook is on the right instruction and register. The zoom maths are exact, the gate is tested
  against every mutation I tried, and the shared pad_inject change can't affect skips or flow.
- **Before merging (V1):** the FOV setter's own projection rebuild bypasses the hook, and it runs
  on every zoom. Either confirm on the PC that no frame renders between it and the next update, or
  hook the builder itself, with the main-camera check from V2.
- **V2 and V3** decide whether the slider stays consistent in turret or vehicle sections and
  across cutscene ends. They need one PC session at `fov = 90` with per-frame logs, and they can
  follow the merge.
