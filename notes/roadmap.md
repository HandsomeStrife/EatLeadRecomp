# Feature roadmap (agreed with Dan 2026-12-07: "ALL of those features")

| Feature | Cluster | Owner (investigation) | Status |
|-|-|-|-|
| 60fps mode + 30/60 toggle | timing | matt-hazard-fps | built, Windows play-test in progress |
| Quit Game (main + pause menu) | menu/UI | matt-hazard-menu | investigating |
| PC settings menu (resolution, window mode, fps, vsync, quality) | menu/UI | matt-hazard-menu (after quit) | queued |
| Subtitle size/background options | menu/UI | matt-hazard-menu | queued |
| Keyboard + mouse mode (raw aim, rebinding, KB glyphs) | input | matt-hazard-kbm | investigating |
| Camera/aim invert + sensitivity | input | matt-hazard-kbm | queued |
| FOV slider | camera | matt-hazard-kbm (camera code) | queued |
| Debug free camera | camera | matt-hazard-kbm | queued |
| Skip intro logos | flow | matt-hazard-fps | investigating |
| Skippable cutscenes | flow | matt-hazard-fps | investigating |
| Faster loading | flow | matt-hazard-fps | investigating |
| Pause + mute on focus loss | flow | matt-hazard-fps | investigating |
| FPS counter | runtime | ReXGlue overlay? | check |
| Crate decal flicker | gfx | matt-hazard-gfx | investigating |
| HD/4K quality pass | gfx | matt-hazard-gfx | planning |

| Save state / resume (nice to have) | saves | matt-hazard-kbm | investigating |

| In-game PC Settings menu exposing EVERY port option (Dan requirement) | menu/UI | matt-hazard-menu (after quit) | queued |

Rule: only one worker edits port/src at a time. Implementations are serialised; investigations can run in parallel.
| Shader stalls + modern visual techniques | gfx | matt-hazard-shaders | researching |
