# Field of view and subtitles (feature/fov-subtitles, 2026-12-07)

The branch is cut from **feature/flow** (PR #6), not main. The FOV gate needs flow's `game_state`: whether we're in a level, the player-camera signal,
the pause latch and the checked cutscene read. Reimplementing those on a main-based branch would put mid hooks at the same addresses, which codegen
rejects at merge. So this PR stacks on #6.

## 1. Field of view: `eatlead.fov`

### How the game does it (verified at runtime)
- **Where the FOV is set:** the script sets the camera FOV with **`gcDoCameraOp` op 1** (Execute 0x822527F0, jump table 0x82008BA8).
  It calls 0x821D7AC8(cam, fov, ticks), which blends **camera +0xDBC** (current) toward +0xDC0 (target).
  Camera object 0x825CF3B0. Op 2 does the same for +0xDD4, the other projection mode.
- **Where it's used:** every frame the camera update 0x821729A8 advances the blend and calls the projection builder **0x8210E450**(cam+0x11C0,
  fov=+0xDBC, near=+0x11EC, -far=+0x11FC).
  - That builder, through 0x820EB1B0, treats the FOV as **horizontal degrees at the viewport aspect**:
    `vfov = 2·atan(tan(fov/2)/aspect)` when the aspect is above 1. Constants: π/360 at 0x82003654, 57.3 and 2 at 0x820019B0/AC.
  - The guest always renders 1280x720 (16:9), so a horizontal FOV at 16:9 is the whole story. Hor+ holds: vertical follows the aspect,
    and the presenter letterboxes other window shapes.
- **Values seen**, from op 1 and the projection, headless and on Windows:

  | Context | FOV |
  |-|-|
  | Front end | 75, never set by op 1 |
  | Cutscene (`Camera_CinematicFOV`) | 70 |
  | Gameplay (`Camera_FollowFoV`) | 60 |
  | Zoom (LT) | 48 = 60 × 0.8, blended in 120 ticks and back in 300 |
  | Sprint (LB), RB, RT | no change |

  - Patching `Camera_FollowFoV` in memory to 80 made the level-start op 1 set 80. That's the link.
- **Op 1's timing is no use for telling cutscene from gameplay:** the cinematic 70 is set about 13 ms *before* the cutscene manager is active,
  and the gameplay 60 after a skip is set while it's still active.

### What the port does
- **Mid hook at the projection builder's entry, 0x8210E450** (r3 = the camera's projection, f1 = the FOV, lr = the caller) rescales the
  FOV argument only. +0xDBC, the blends and every other reader keep the game's value. (Before the PR #7 review, V1, the hook sat on
  one call site, 0x82172A48, so the builder's other callers bypassed it.)
  - **Callers seen headless** (run V, `fov=90`, every build logged): the per-frame update (from 0x82172A4C) every frame;
    **0x82135F38** (from 0x82136078), which rebuilds the main camera's projection at map changes (with 75) and builds dozens of
    other projections (lights, shadows, other objects, from two threads); **0x821726D0**, op 1's own rebuild, never built the
    main camera's projection in that run, zoom in and out included. The review's one-frame-60 scenario didn't occur headless, and
    the hook now covers every path anyway.
- **Only the main camera** (V2): scaling needs r3 == 0x825CF3B0 + 0x11C0 (0x825D0570), the camera op 1 sets. Every other
  projection the builder makes is left alone, whatever the frame is doing.
- **Mapping** (`eatlead_fov_logic.h`): `fov' = 2·atan(tan(fov/2)·tan(S/2)/tan(30°))`.
  - The gameplay 60 becomes the setting S exactly.
  - Zoom keeps the game's magnification relative to the base: 48 → 75.3 at S=90.
  - **From 60 to 70 the result fades from the mapping to the game's own value** (V3): the cutscene's 70 is never scaled, and a
    blend between 70 and 60 (a cutscene handing back with a blend) moves smoothly instead of jumping at 60. Above 70 the game's
    value is kept. Before, anything over 60.01 was left alone, so such a blend snapped to S on reaching 60.
- **Gate:** scale when it's the main camera, **and** in a level, **and** (the player camera ran in the last 150 ms, **or** paused
  with no cutscene).
  - The player camera signal lags a cutscene's start by a few frames, and the cutscene sets its 70 first; the 60-70 band keeps
    that frame unscaled.
  - The pause menu and tutorial popups keep the scaled view, so the background doesn't jump.
  - A cutscene (no player camera) keeps its own FOV, including when paused.
  - Left as is: a cutscene shot with a lens under 60, in its first 150 ms before the player-camera signal lapses, is scaled. None
    seen in level 1.
- **Cost:** the builder runs dozens of times a frame. A first version read the full game state (map name under a mutex, the
  checked cutscene read) on every call. Under a loaded host (load average about 50) that slowed the headless game enough that
  the scripted press timings drifted: fov V's zoom and flow G's focus check failed, while the flow branch's build passed the same
  check at the same load. Any projection that isn't the main camera's now returns at once; all suites pass again under that load.
- **Threads** (V4): the builder runs on more than one guest thread, so `game_state`'s pause flag and player-camera time are
  atomics now; the debug logging takes a lock.
- **Setting:** `eatlead.fov` is i32, 50-110, default 60, applied live. Its description: "Field of view: the gameplay camera's horizontal FOV in
  degrees (60 is the original). Zoom keeps its magnification; cutscenes and menus keep theirs".
- **HUD and crosshair:** the reticle is drawn at screen centre and the camera aims through the centre, so a wider FOV keeps it aligned.
  - Checked on Windows at 60 and 90, unzoomed and zoomed: the reticle is centred in all four shots.
  - HUD elements are screen-space and don't depend on the FOV.
  - Not checked: on-screen markers that project world positions (the grenade arrow, the boss tap marker). They use the game's own projection,
    so they should follow it.

### Tests
- **Unit tests,** `port/tests/fov_logic_test.cpp`: the mapping (exact at 60/50/110, zoom magnification kept, order kept), the gate
  (main camera only, level, player camera, pause, cutscene), and the 60-70 band (70 and 75 kept, the mapping continuous from 40 to
  70 at S = 50, 90 and 110).
- **Headless,** `port/tests/headless/fov_suite.sh`, 17 checks, all PASS at load average 49-63:
  - Both runs play `port/tests/autoplay/fov.txt`, which waits on the game's log for each step (map loads, the Intro movie, the
    cutscene's 70, the pause flag for each popup) instead of wall-clock presses. The wall-clock version failed under load: a
    popup paused the game where the script expected gameplay. Windows are bounded by script markers.
  - run V (`fov=90`, every main-camera build logged with `eatlead_debug.log_fov_every_call`): the script finished with 0 failures;
    front end 75 and cutscene 70 never scaled, including while the cutscene is paused; gameplay 60 → 90; zoom 48 → 75.3 inside
    the gameplay window; the per-frame update and 0x82135F38 both go through the hook, and other projections are left alone; no
    gameplay build keeps 60, 48 or anything under 60, zoom in and out included; the pause menu over gameplay keeps 90 (window
    from 1 s after the pause flag).
  - run D (default): the script finished; gameplay 60, nothing scaled.
- **Mutations, all KILLED:**
  - Unit tests:
    - the value rule (before the band)
    - the level rule
    - the pause rule
    - pause during a cutscene
    - linear instead of tangent scaling
    - no main-camera check (V2)
    - the old hard threshold at 60, the band scaled throughout, the band left as the game's (V3)
  - Headless:
    - the value rule (the cutscene's first-frame 70 got scaled)
    - the pause rule
    - every projection treated as the main camera's (V2): "other cameras are left alone" fails
    - the hook back on the 0x82172A48 call site (V1): the coverage checks fail
    - on the autoplay version, the pause rule off: "the pause menu keeps the scaled view" fails. (It survived while that window
      began at the START press, whose first frames still count as player-camera frames; the window now starts 1 s after the pause.)
- **Not tested:** the atomics (V4). They change no behaviour.
- **Windows (Dan's PC, 23:49-23:52, f735790, depth-bias SDK, shipping defaults, under `pc.lock`, game closed after each run):**
  - Runs `fov60` and `fov90`.
  - Logs as on Linux.
  - Screenshots (`hw/fov{60,90}-{1-gameplay,2-zoomed}.png` in the matt-hazard-fps scratchpad, not committed): clearly wider at 90,
    with the reticle centred.

- **Windows zoom check for the PR #7 review (Dan's PC, 03:27-03:28 on 2026-12-08, run `fovzoom`, under `pc.lock`, game closed after):**
  - `fov=90`, every main-camera build logged, LT pressed 9 times (holds from 0.2 s to 4 s, three quick taps).
  - About 4,900 main-camera builds logged. Every gameplay one is scaled: 60 → 90 (1,746), 48 → 75.3 (582), and each blend step in
    between (57.5 → 87.1 and so on). **Not one build in gameplay kept 60 or 48.** Cutscene 70 and front-end 75 kept.
  - Builders seen: the per-frame update and 0x82135F38 (map changes, 75), as on Linux. 0x821726D0 never built the main camera's
    projection.
  - The PC's screen was locked, so the window never had focus and the screenshots show the desktop; the logs are unaffected (the
    focus pause opened the pause menu once, which the script closed). The earlier fov60/fov90 screenshots stand.

### pad_inject
- `eatlead_debug.pad_script` now takes `lt`/`rt` and holds, as `secs:button/polls`, so the tests can zoom.

## 2. Subtitles: the game has none
- **No subtitle system in the data or the exe:**
  - **Data:** no subtitle, caption or dialogue-text names in the `.gam`. No `DG_` subtitle dialog among the 256 UI/dialog names; the dialogs are
    HUD, pause, options, loading, death (`DG_PlayerDeath`), boss melee, yes/no and so on.
  - **Exe:** no subtitle or caption strings.
  - **Options menu:** no "Subtitles" entry in any language's `.loc`.
- **Voice lines have no text.** Level text files (`Maps/eng/*.loc`) hold objectives and room names, plus voice-line IDs (`vo_matt_idle_01`…)
  with no text for them.
- The few long English lines in `Games/eng/*.loc` ("If you're not going to play, at least leave me in a restaurant…") are **loading-screen
  hints** (`UI_SetHIntText` / `TP_Hint`), not captions.
- **So size and background options have nothing to apply to.** Real subtitles would need a host-side system, which in turn needs:
  - the text for every voice line, which isn't in the game files and would have to be authored or transcribed;
  - a hook on VO playback, to know which line plays and when.

  That's a separate, much larger feature (transcription is the cost) and was not started. **Decision needed: drop it, or scope it as its own job.**
