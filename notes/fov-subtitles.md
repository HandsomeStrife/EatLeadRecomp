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
- **Mid hook at 0x82172A48** (the projection call, f1 = FOV) rescales that argument only. +0xDBC, the blends and every other reader keep
  the game's value.
- **Mapping** (`eatlead_fov_logic.h`): `fov' = 2·atan(tan(fov/2)·tan(S/2)/tan(30°))`.
  - The gameplay 60 becomes the setting S exactly.
  - Zoom keeps the game's magnification relative to the base: 48 → 75.3 at S=90.
- **Gate:** scale when in a level, **and** the game FOV is at most 60, **and** (the player camera ran this frame, **or** paused with no cutscene).
  - The player camera is never wider than 60, so the cutscene's 70 on its first frame and the front end's 75 are never scaled.
  - The pause menu and tutorial popups keep the scaled view, so the background doesn't jump.
  - A cutscene (no player camera) keeps its own FOV, including when paused.
- **Setting:** `eatlead.fov` is i32, 50-110, default 60, applied live. Its description: "Field of view: the gameplay camera's horizontal FOV in
  degrees (60 is the original). Zoom keeps its magnification; cutscenes and menus keep theirs".
- **HUD and crosshair:** the reticle is drawn at screen centre and the camera aims through the centre, so a wider FOV keeps it aligned.
  - Checked on Windows at 60 and 90, unzoomed and zoomed: the reticle is centred in all four shots.
  - HUD elements are screen-space and don't depend on the FOV.
  - Not checked: on-screen markers that project world positions (the grenade arrow, the boss tap marker). They use the game's own projection,
    so they should follow it.

### Tests
- **Unit tests,** `port/tests/fov_logic_test.cpp`: the mapping (exact at 60/50/110, zoom magnification kept, order kept) and the gate.
- **Headless,** `port/tests/headless/fov_suite.sh`, 9 checks, all PASS:
  - run V (`fov=90`): front end 75 and cutscene 70 never scaled, gameplay 60 → 90, zoom 48 → 75.3, the pause menu keeps 90;
  - run D (default): nothing scaled.
- **Mutations, all KILLED:**
  - Unit tests:
    - the value rule
    - the level rule
    - the pause rule
    - pause during a cutscene
    - linear instead of tangent scaling
  - Headless:
    - the value rule (the cutscene's first-frame 70 got scaled)
    - the pause rule
- **Windows (Dan's PC, 23:49-23:52, f735790, depth-bias SDK, shipping defaults, under `pc.lock`, game closed after each run):**
  - Runs `fov60` and `fov90`.
  - Logs as on Linux.
  - Screenshots (`hw/fov{60,90}-{1-gameplay,2-zoomed}.png` in the matt-hazard-fps scratchpad, not committed): clearly wider at 90,
    with the reticle centred.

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
