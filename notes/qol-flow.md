# Quality-of-life features: flow investigation (2026-12-07)

This is a read-only investigation: no `port/src` changes were made. Static analysis used capstone over `recomp/image.bin`
(scripts in the session scratchpad) and the `.gam` script data in `game/disc/Games/0000000100000001.gam`.
Runtime facts come from the Linux headless runs in `notes/60fps.md` section 8.

## TL;DR

| Feature | What exists today | Proposed hook | Effort | Risk |
|-|-|-|-|-|
| a) Skip intro logos | The four logos are script-driven (`PlayIntroMovies` graph in the `.gam`). They all go through **PlayMovie 0x8225D958**. VCS/VE and Dolby already skip with a button after 1.5 s; Legal and D3 can't be skipped. | Wrap 0x8225D958 and return 1 ("played") without playing when the name is in the skip list. Flag `eatlead.skip_intro` | 0.5 day | Low |
| b) Skippable cutscenes | **Both kinds already have a skip.** FMV: PlayMovie's own skip (per-movie flag, 1.5 s minimum). In-engine: **CinematicSkip 0x8225F3A8**, which fast-forwards the cinematic muted behind the `DG_Skipping` screen. | Probably none. Optionally force-allow the FMV skip for unskippable story movies (flag), and map a keyboard key | 0-1 day | Low; force-skipping a scripted movie could miss a script side effect |
| c) Faster loading | The `.gam` variable **`LoadingMapMinTime = 2.0 s`** sets a minimum map load time. Save/profile ops hold their message for **at least 1.0 s** (spin-wait 0x821672B0). No disc-speed throttling found in the exe. | Zero the save minimum with a detour on 0x8216C8C0 (returns 1.0f). Load-time breakdown needs a runtime trace first (plan below) | 0.5 day to measure, 0.5-1 day per fix | Low (save wait); medium (min load time: the script variable has to be found at runtime) |
| d) Pause and mute on focus loss | **Mute already exists:** `apu.mute_unfocused=true` (ReXGlue setting, off by default). Pause is script-driven (`CTRL_HumanBiped.ProcessPauseMenu`, `PauseDisabled`) and opened by START. | Detour the game's XInputGetState wrapper **0x82268C50** and OR in START for a few polls when focus is lost during gameplay | 1 day | Medium: START means something else in menus, so it must only fire in the gameplay loop |
| fps counter | **Already in ReXGlue:** F3 (`ui.bind.debug`) opens the debug overlay with "Guest: N FPS (ms)" from `GetFrameStats`. | None | 0 | None |

## a) Intro logo movies

### Flow
- `.gam` script graph "Intro Movies" (offset 0x16FD78) has a `PlayIntroMovies` variable and `BUILD_GOLD` (=1.0) and `BUILD_DEMO` gates.
  It then plays four movie nodes in order: **Legal, D3_Logo, VCS_VE_Logo, Dolby** (`.gam` offsets 0x170104, 0x1701C4, 0x170284, 0x170344).
  `Movies/Attract.wmv` and `Movies/eng/Intro.wmv` are separate nodes (attract loop; story intro, offset 0x23C7740).
- Two script-node classes call PlayMovie. Their vtable slots are at 0x8200AA24 and 0x8200B63C:
  - **0x8225E510**: skippable = `obj+0x2C`, name in r25 (call at 0x8225E628)
  - **0x8225E638**: name copied from `obj+0xC`, skippable = `obj+0x38` (call at 0x8225E9FC)
- **PlayMovie 0x8225D958**(r3=world `[0x824FA3B0]`, r4=movie name, r5=skippable, r6/r7/r8=follow-up script context, f1).
  - If the movie-pause refcount `[0x8244DDB4] > 0`, it returns 3 at once.
  - It calls 0x82125840 (paired with 0x82125898 at exit) and two 0x82135C00 ticks, then opens the movie with
    **OpenMovie 0x820AFB90**(name). OpenMovie formats `Movies\%s.wmv` (0x820032C8), creates the player with
    0x822EC038, and stores the player at `[0x8244DEEC]`.
  - The loop 0x8225DBD0-0x8225DD28 decodes and presents via 0x82106EF8 and runs script ticks.
  - Close: 0x820AFC90 (close), 0x820B96D0, 0x82125898 and 0x820BA220.
  - Return values: **0** open failed, **1** played to the end, **2** skipped, **3** blocked by pause.
- **Built-in skip** (0x8225DCA4-0x8225DD1C):
  - It only applies when `skippable != 0` and at least **1.5 s** (`[0x82018300]` divided by the QPC period) have passed.
  - Inputs: the active pad is `[0x82419364]`. If it is >= 0, the game reads the byte at `0x824BACD0 + pad*0x844 + 0x3C5`,
    otherwise it calls 0x8216E6A8(0, 0x28). A non-zero value skips. Two other flags also skip: `[0x8244FC88+0x9F5]` and
    `[0x824B8C88+0x1D]`.
  - Which physical button 0x3C5 is goes to the input investigation. 0x8216E6A8 is a lookup with argument 0x28.
- **Per-movie skippable flags (`.gam`):** the byte after each name hash is 0 for Legal and D3_Logo, and 1 for VCS_VE_Logo and Dolby.
  That matches the usual console rule that legal and publisher logos can't be skipped. It is *probably* the field that ends up in
  `obj+0x2C`/`0x38`. Confirm at runtime by logging r5 in the proposed hook.

### Proposed hook
```
REX_HOOK_RAW(sub_8225D958):
  name = guest string at r4
  if eatlead.skip_intro and name in {"D3_Logo","VCS_VE_Logo","Dolby"} (+ "Legal" when eatlead.skip_legal):
      r3 = 1; return          // "played to the end", so the script continues to the next node
  else __imp__sub_8225D958(ctx, base)
```
- It returns before PlayMovie does anything, so none of its paired begin/end calls (0x82125840/0x82125898,
  0x820AFB90/0x820AFC90) run, and nothing is left unbalanced.
- **Legal screen:** it is the rating, copyright and trademark notice. For a private port nothing requires it.
  I suggest showing it by default but making it skippable (force r5=1 for "Legal" only), with `eatlead.skip_legal` to drop it entirely.
- Saving: about 29 s per boot plus Dolby's length (measured on Linux: Legal 6.0 s, D3 5.2 s, VCS/VE 17.9 s; Dolby's end wasn't logged).
- Effort: about half a day. Risk: low. If the script waits on a movie-end event rather than the return value, the next node may
  never start. In that case return 2 instead. Test both.

## b) Cutscenes

### FMV cutscenes (e.g. `Movies/eng/Intro.wmv`)
- They play through the same PlayMovie, so they already skip with a button after 1.5 s **when the node's flag is set**.
  Intro's node layout differs from the logo nodes (it's a different node class), so its flag hasn't been read yet.
  Check it at runtime with the same r5 log.
- Option: `eatlead.force_skippable_movies` sets r5=1 in the PlayMovie wrapper for every movie except Legal.

### In-engine cinematics (`Cinematics/*.cin`, 188 files)
- **CinematicSkip 0x8225F3A8**. Only caller: 0x8225F86C, i.e. it runs once per frame from 0x8225F858 in the gameplay loop body.
  I mislabelled this as a "warm-up" loop in 60fps.md section 3; it is the cinematic skip.
  - Preconditions: the active cine manager `[0x824FA3E8 + [0x824FA3F0]*4]` must exist, its `+0xF8` controller must be non-null,
    and `+0xC4` (skippable) must be non-zero.
  - Trigger: the pad byte `0x824BACD0 + pad*0x844 + 0x31D` (a different button from the FMV skip), or
    `[0x8244FC88+0x9DD]` / `[0x8244FC88+0x6C5]`.
  - It also requires the cinematic to have run for at least `600 * 1.5` ticks (`[0x82013970]` = 1.5 s, compared with `controller+0x10`),
    unless `controller+0x3A` is set.
  - Skip: it saves the volume `[0x824110A0]` and sets it to 0, then sets 0x824110B5. It calls 0x82248768, then runs
    pre-tick, world tick and frame end (0x8225F2D0 / 0x8225E028 / 0x8225F858) with no rendering, as fast as the CPU allows.
    Every `[0x82000C98]`=1.0 s it presents a "Skipping" frame (0x8217F418; the `DG_Skipping` UI). It stops when
    the cine controller goes away, the world reports done, or after 4 checks with no cine.
    Then 0x8225CCE0 runs, the volume is restored, and 0x822341C0 runs.
- So in-engine cutscenes are already skippable, after 1.5 s, where the content marks them skippable. They are fast-forwarded,
  not cut, so script side effects still happen. This is the right design and doesn't need replacing.
- Possible tweaks:
  - Drop the 1.5 s minimum: a mid hook at 0x8225F518 forcing the compare to pass.
  - Force `+0xC4`.
  - Map a keyboard key. That belongs to the input worker; tell them the two pad offsets 0x31D and 0x3C5.
  - At 60 fps the fast-forward is CPU-bound, so ticks per frame doesn't change it.

## c) Loading

### Artificial waits found
1. **`LoadingMapMinTime` = 2.0** (`.gam` offset 0x366B; the float 0x40000000 is at 0x36A0). The comment next to it says
   "NOTE: No min load time for main menu". It is a script variable, so the wait is in script, not the exe. This is the main candidate:
   up to 2 s per map load when real IO is faster than that, which on a local SSD it will be.
   - How to defeat it without touching `game/`: after the `.gam` loads, find the variable object by name hash
     `0x00112149` (the u32 after the name) and write 0.0 to its value. The other route is a hook in the script variable read path. Both need
     a runtime session to locate the in-memory object. Effort 0.5-1 day.
2. **Save/profile minimum display time 1.0 s.** The spin-wait 0x821672B0(timer{f64 min_s, u64 qpc_start}) yields via
   0x82090000 until the time passes. The minimum comes from 0x8216C8C0 (`return 1.0f`, `[0x82000A10]`) for the profile/save ops
   0x821760F8, 0x82176380, 0x82176510, 0x82176A40, 0x82176E88 and 0x821CFE38. 0x8217B738 uses 0x821690F8 (`return 0.0f`).
   - Hook: `REX_HOOK(sub_8216C8C0, ...)` returning 0.0f behind `eatlead.fast_saves`. Effort 1 hour, low risk.
     On the console this existed so the "saving, don't turn off" message stayed visible; a PC doesn't need it.
3. Not throttling: the FMV timer and the cinematic-skip 1 s present are pacing, not load waits.
   I found no disc-read throttle in the exe: no sleeps around the NtReadFile callers in the asset loader 0x820FEEC0 region.
   That is a static-only check.

### Measurement plan (needs a level load, so a controller or input injection)
- Run with `--log.level=debug` and add a temporary hook that logs timestamps at: loading-screen show/hide (script events
  `UILoadingScreenShown` / `LoadComplete`), the first and last file open of the load, and the first gameplay frame
  (the first call to 0x8225E028 after the load).
- Split the time into IO (file opens/reads), CPU (deserialise, the shader cache on first run, D3D12 PSO creation), and
  idle-waiting (frames presented while nothing is read: the min-load-time signature).
- With `eatlead.log_frame_stats`, a loading screen also shows up as an fps dip, which helps find the windows in Dan's logs.

## d) Pause and mute on focus loss

### Mute: already in ReXGlue
- `apu.mute_unfocused` (bool, default false) in `AudioSettings`. The UI system calls `IAudioSystem::SetFocused` on focus changes
  (`src/ui/ui_system.cpp:351`). It needs no code: set it in `eatlead.toml` (`[apu] mute_unfocused = true`), or `Set()` it
  at the title layer in `EatleadApp::OnConfigure` to make it the port default.

### Pause: trigger the game's own pause menu
- The pause menu is script-driven. `CTRL_HumanBiped` has `ProcessPauseMenu`, `HasProcessedPauseMenu` and `PauseDisabled`
  (`.gam` 0x99D2E3), and the script system raises `OnGamePaused` / `OnGameUnpaused` (event names at 0x82017B20 / 0x82017B10,
  registered in 0x82238DE0). The exe has no "pause" entry point to call directly. The game opens the menu from START.
- **Proposed:** a detour on **0x82268C50**, the game's XInputGetState wrapper (it tail-calls `__imp__XamInputGetState`). Callers:
  0x820AE700 (per-pad poll) and 0x820E1578.
  - On a `kFocusLost` event (or `IUISystem::IsFocused()` going false), while in gameplay, OR `XINPUT_GAMEPAD_START` (0x0010)
    into `wButtons` of the returned state for the active pad (`[0x82419364]`) for about 3 polls, then release.
    The game sees a normal START press and opens its own menu, with its own pause, music duck and UI. On focus regain, do nothing:
    Dan resumes from the menu.
  - **In gameplay** = inside the gameplay frame loop 0x8225F8A8 (detour it and set a flag while it runs), and no cinematic active
    (`[0x824FA3E8 + [0x824FA3F0]*4]` null or `+0xF8` null). Don't inject in front-end menus, FMVs or cinematics: there START
    means confirm or skip.
  - `PauseDisabled` is respected naturally, because the script ignores START then.
- A harder alternative: suspend the guest threads on focus loss. ReXGlue has no title-wide pause (only `KernelThread::Suspend`),
  and freezing mid-frame risks D3D/audio timeouts. Not recommended.
- Effort about 1 day including testing. Risk medium: wrong-context injection, and a coordination point with the input worker.
  If they also detour 0x82268C50, merge the two into one hook.

## FPS counter
- ReXGlue's debug overlay (`ui.bind.debug`, **F3** by default) shows `Guest: N FPS (ms)` from `IGraphicsSystem::GetFrameStats`
  (`src/ui/overlay/debug_overlay.cpp`). It is available in the current build. `eatlead.log_frame_stats` gives the same numbers in the log.

## Open questions for runtime
1. Confirm r5 (skippable) per movie in PlayMovie, and whether the script advances on the return value (1 or 2) for a skipped logo.
2. **Answered (2026-12-07):** the pad struct (0x824BACD0, 0x844 per pad) is filled by 0x820AE748 from XINPUT_STATE into 0x18-byte
   slots, value at slot+4. 0x820B97E0 then sets **slot+5 = pressed this frame** (now down, last frame up).
   - Slot 0x318 is a copy of the START slot (0x1E0), so **0x31D = START just pressed**. That's the in-engine cinematic skip.
     The no-pad fallback 0x8216E6A8(0, 0x21) uses slot 0x21 = 0x318, which agrees.
   - Slot 0x3C0 is set to `A || START` (0x820AEA44-0x820AEA6C), so **0x3C5 = A or START just pressed**. That's the FMV skip.
     The fallback slot 0x28 = 0x3C0 agrees.
   - Other slots: A=0x150, B=0x168, X=0x180, Y=0x198, START=0x1E0, BACK=0x1F8, LB=0xF0, RB=0x120, LT=0x108, RT=0x138,
     d-pad up/down/left/right = 0x90/0xA8/0xC0/0xD8, LS/RS click = 0x60/0x78, sticks at 0x00/0x18/0x30/0x48 (+4 value).
   - CinematicSkip gates, all in 0x8225F3A8:
     - (1) the active cine manager `[0x824FA3E8+[0x824FA3F0]*4]` exists with a controller at +0xF8;
     - (2) **per-cinematic flag** manager+0xC4 != 0. Its writer wasn't pinned down statically; it is probably deserialised from content;
     - (3) START was pressed this frame (or one of the flags 0x8244FC88+0x9DD / +0x6C5 is set);
     - (4) **minimum time**: controller+0x10 >= 600*1.5 = 900 ticks (1.5 s into the cutscene), waived when controller+0x3A is set.
   - The skip code has no "seen before" check. If something like that exists, it would have to be whatever sets +0xC4.
3. Find the in-memory `LoadingMapMinTime` variable, then time one map load with and without it.

### Runtime result (Dan, 2026-12-07, ROV run): in-engine cutscene with Sonny Tang
- START opened the pause menu, and A did nothing. No "Skipping..." screen appeared, so CinematicSkip's gates didn't pass. The likely cause is the
  per-cinematic flag manager+0xC4 = 0 for this cutscene (gate 2). The pause menu has no skip option either: the English `.loc` has only
  "Skipping..." (the DG_Skipping screen) and "Skip To Encounter", which sits among what look like debug/cheat strings.
- **Proposed fix (needs a 'go' for port/src):** two mid hooks in CinematicSkip 0x8225F3A8, behind `eatlead.skip_cutscenes`:
  1. 0x8225F434 (`cmplwi r11,0` on `+0xC4`): force r11=1, so every in-engine cutscene is skippable.
  2. 0x8225F45C (the `lbzx` of pad byte 0x31D): read **BACK** instead (slot 0x1F8+5 = 0x1FD, i.e. r11 = pad base + 0x1FD).
     START stays pause and BACK skips, with no clash with the pause script, which also reads START.
     Keep the 1.5 s minimum, or waive it via controller+0x3A.
  - Skipping runs the game's own fast-forward (muted world ticks until the cine controller goes away), so script side effects
    still happen. Risk: low-medium. A cutscene that the content never marked skippable may have a trigger that assumes real-time
    playback. Watch for a soft-lock after the skip. Effort: about half a day including testing on this cutscene.

### Design requirement (manager/Dan, 2026-12-07): skippable, but the intended experience is the default
Cutscenes must play out normally for anyone who doesn't ask to skip. Skipping must be a deliberate act, never a side effect
of a normal press. Proposed design (not implemented):
- **Default behaviour unchanged.** Nothing is skipped unless the player holds a button. START stays pause, and A and the other buttons do nothing in a
  cutscene, exactly as now.
- **Hold BACK for about 1 s to skip** (not a single press). It is the same deliberate input modern games use, and a stray tap can't cut a scene.
  It's implemented in the CinematicSkip hook: track how long the BACK slot (+4 value) has been held across frames, and fire on 1 s.
- **Visible hint.** When any pad button is pressed during a cutscene, show a small "Hold BACK to skip" prompt for a few seconds through
  a ReXGlue overlay (ImGui, host side). The game's UI and data aren't touched. Without the prompt nobody would discover the feature.
- **Setting `eatlead.cutscene_skip` = `seen` (default) | `always` | `off`:**
  - `seen`: skipping is allowed only for cutscenes already watched to the end once (on any save), so a first viewing always plays in full.
    A watched-cutscene list lives in a small port-side file under `app.user_root` (`eatlead_seen_cutscenes.txt`). The game's saves are not touched.
  - `always`: for replays and speedruns.
  - `off`: retail behaviour, where only content-flagged cutscenes skip, via START.
  - Cutscenes the content already marks skippable keep their retail START skip in every mode.
- **FMV cutscenes** (`Intro.wmv` etc.) get the same policy in the PlayMovie wrapper. The boot logos are a separate setting (`eatlead.skip_intro`).
- **Skip = the game's own fast-forward** (muted world ticks until the cine controller ends), so story triggers, checkpoints
  and dialogue flags still fire. That is the main protection against breaking "intended functionality". Nothing is cut out of the simulation.
- **Open RE item for `seen`:** a stable per-cutscene ID. Candidates are the `.cin` file hash name (Cinematics/*.cin are named by
  16-hex hashes) or the cine controller's resource handle. It needs a runtime look at the controller (+0xF8 object) during a cutscene.
- Effort: about 1.5-2 days (hold-to-skip plus gate override half a day, overlay prompt half a day, `seen` tracking and ID RE half to one day),
  then a playthrough check that skipped scenes don't soft-lock.

### Revised design (manager/Dan, 2026-12-07): START (pause), then Y to skip, shown on screen
Flow: during an in-engine (or FMV) cutscene the player presses START. The game's own pause menu opens as now, and **a small
"Y  Skip cutscene" prompt is drawn under it**. Pressing Y closes the pause menu and runs the game's own skip (fast-forward). Any
other choice in the pause menu behaves as retail, so the cutscene simply continues.

Building blocks (all found statically; nothing is implemented):
- **"In a cutscene"**: the active cine manager `[0x824FA3E8 + [0x824FA3F0]*4]` exists and has a controller at `+0xF8`. These are CinematicSkip's own preconditions.
- **"Paused"**: the world tick 0x8225E028 skips time when `level+0x168` bit 0x20 is set, or when 0x82172770(`[0x824FA410]+0x10`) returns true
  (the result sits in r11 at 0x8225E068). A mid hook there latches `paused` each frame.
- **Y edge**: pad slot Y = 0x198, `+5` = pressed this frame (0x824BACD0 + pad*0x844, active pad `[0x82419364]`).
- **Triggering the skip**: CinematicSkip 0x8225F3A8 already accepts non-pad triggers, the bytes `0x8244FC88+0x6C5` and `+0x9DD`. Their offsets fit
  the same 0x18-byte slot layout (slots 72 and 105, +5 = just pressed). That looks like the dev-kit keyboard device, unused in retail.
  A hook can set one of them for one frame to fire the stock skip path, plus force the `+0xC4` skippable gate (mid hook at 0x8225F434).
  The 1.5 s minimum can stay.
- **Closing the menu**: inject the game's own "resume" input for one poll in the XInputGetState wrapper 0x82268C50 (START, or B
  if that's the menu's back button; Dan can tell us), then fire the skip on the next frame once `paused` is false.
- **The prompt**: a port overlay registered with `IUISystem::AddOverlays` (no hotkey, `default_key = kNone`), drawn as a no-input ImGui
  window, and shown or hidden with `ShowOverlay` whenever `paused && in_cutscene`. It is host-side text, so the game's UI and data are untouched.
  Bonus: in `seen`-style modes it can say "Y  Skip cutscene (already watched)".
- **Check with Dan first:** does Y already do anything in the pause menu? If it does, pick another free button (X or RB) and say so in the prompt.
- Effort: about 1.5 days (pause latch + skip trigger + menu close half a day, overlay half a day, testing on the Sonny Tang scene half a day).
  Risk: medium. The menu-close injection is the fragile part; verify it doesn't select a menu item instead.
- **Dan, 2026-12-07:** Y does nothing in the pause menu, so Y is free and the prompt is "Y  Skip cutscene". Still open: which button resumes
  from the pause menu (START or B). That is the input the hook injects to close the menu before firing the skip.
- **Dan, 2026-12-07:** both START and B resume from the pause menu. Inject **B**: it only ever closes the menu, whereas START toggles pause, so
  a mistimed START could reopen the menu or pause again right after the skip. Design is settled; it is waiting for a go to implement in port/src.

## Implementation (feature/skips, 2026-12-07)

### Settings (all registered, all shown in the settings overlay)
| Setting | Type / values | Default | When it applies | Description (help text) |
|-|-|-|-|-|
| `eatlead.fps` | i32, `30` or `60` | 60 | after a restart (`kRequiresRestart`; was `kLockedInGame`, which refused every in-game write) | Frame rate. 60 runs the engine's own 60 Hz mode; 30 is the original console behaviour |
| `eatlead.log_frame_stats` | bool | false | immediately | Write ticks per frame, the present interval and fps to the log about once a second |
| `eatlead.skip_intro` | bool | true | after a restart (the movies only play at boot) | Skip intro movies: boot straight to the title screen without the Legal, D3, VCS/VE and Dolby movies |
| `eatlead.always_skippable_cutscenes` | bool | true | immediately | Skippable cutscenes: START, then Y in a cutscene; movies skip with A or START |
| `eatlead_cutscenes.debug_log_hooks_s` | i32, 0-3600 | 0 | immediately, `kDebugOnly` (hidden in Release menus) | Debug: log hook hit counts every N seconds |

### `port/src/eatlead_skip_intro.cpp`
- `REX_HOOK_RAW(sub_8225D958)` (PlayMovie). With `skip_intro` on, a movie named Legal, D3_Logo, VCS_VE_Logo or Dolby (case-insensitive) returns 1,
  "played to the end", without opening the file. The "Intro Movies" script then moves to its next node, and the title screen comes up about 1 s after boot
  instead of about 30 s. Every other movie (Attract, Intro, story movies) plays normally. Each movie that does play is logged with PlayMovie's result.
- Nothing else sits between boot and the title screen: the world tick starts about 1 s after the four skips.

### `port/src/eatlead_cutscenes.cpp` (+ `.h`)
- **Movies:** a mid hook at 0x8225D9AC (PlayMovie, after its pause check) forces the `skippable` argument (r17) to 1, so PlayMovie's own skip
  (A or START, pressed, after 1.5 s) works for every movie. A mid hook at 0x8225DCA4 (the loop's skip check) shows "A / START  Skip" once it's allowed.
- **In-engine cutscenes** (START, then Y):
  - a mid hook in the world tick at 0x8225E068 latches "paused" (r11);
  - a mid hook after each pad poll at 0x820AE72C (r29 = XINPUT_STATE, r30 = user) watches the active pad. It does not touch the XInputGetState wrapper 0x82268C50,
    which the KBM work owns. When a cutscene is running (`[0x824FA3E8+[0x824FA3F0]*4]+0xF8`) and the game is paused (latched, or no world tick
    for more than 150 ms), a fresh Y press → OR B into the state for 2 polls (closes the pause menu) → state ClosingMenu → once the world tick reports
    unpaused → SkipPending;
  - while SkipPending, mid hooks in CinematicSkip 0x8225F3A8 force the per-cinematic skippable byte (0x8225F434, r11) and the skip input
    (0x8225F4AC, r11). The game's own 1.5 s minimum stays. The fast-forward starts at 0x8225F520, which logs "skipping cinematic … (Y)" and returns to Idle;
  - timeouts: the menu must close within 2 s, and the skip must start within 3 s, else it gives up and logs that. Without a request of ours nothing is forced,
    so START keeps opening the pause menu, and content-skippable cutscenes keep their retail START skip (logged "retail START").
- **Prompt:** an ImGui dialog (`IUISystem::AddDialog`, no inputs, bottom right). In the pause menu during a cutscene: "Y  Skip cutscene". For 4 s after a
  cutscene starts or after any button press in it: "START, then Y  Skip cutscene" (or "START  Skip cutscene" for content-skippable ones).

### Verification (Linux, headless, null GPU; scripts in the session scratchpad `skiptest/`)
- Suite, 12 assertions, all PASS:
  - defaults: four "skipped movie" lines, no intro movie plays, **Attract still plays** (about 64 s idle), and the world-tick and pad-poll hooks run;
  - `skip_intro=false`: nothing skipped, Legal plays and returns 1, and with cutscenes on, the retail-unskippable Legal is forced skippable;
  - both off: Legal keeps `skippable false (retail false)`.
- Mutation tests, each guard broken, rebuilt and re-run, then restored byte-identical:

  | Mutation | Caught by |
  |-|-|
  | drop the `skip_intro` setting check | KILLED (4 checks) |
  | skip every movie (drop the name filter) | KILLED ("Attract still plays") |
  | drop the `always_skippable_cutscenes` check in the movie hook | KILLED (2 checks) |
  | drop the movie forcing | KILLED (1 check) |

- **Not provable headless:** the in-engine path's later stages. The CinematicSkip hooks (skippable gate, trigger, skip started) report 0 hits on the
  front end, because there is no cinematic. The pause latch and the Y → B → skip sequence need a real cutscene with a pad. Mutating the
  "only while SkipPending" guards would survive this suite. That's the most important thing to check on Dan's PC: START in the Sonny Tang cutscene
  must still open the pause menu, and Y must close it and show the "Skipping..." screen. The log should show
  `Y in the pause menu → pause menu closed → skipping cinematic … (Y) → skip started`.

## Review fixes (feature/skips, 2026-12-07; notes/review-skips-installer.md section 1)
- **State machine moved to `port/src/eatlead_cutscenes_logic.h`** (header only, no SDK). The hooks in `eatlead_cutscenes.cpp`
  only read the game and feed it.
- **S1 (tests):** the tests are committed, see `port/tests/README.md`.
  - `run_unit_tests.sh`: 13 state-machine tests.
  - `headless/skips_suite.sh`: 22 checks.
  - New runs D/E drive a new game into level 1 with synthetic pad presses. Its opening in-engine cutscene is a real test bed:
    START pauses, Y closes the menu and skips (`skipping cinematic … (Y)`).
  - **The reviewer's mutation** (gate hook `if (Enabled())`) now goes red: `D: the skippable gate stays shut until Y` and
    `E: the skippable gate is never forced without Y` (the gate was forced on every frame).
  - Note: in this cutscene START itself still pauses with the mutation, because the pause flag stops CinematicSkip before it reads START.
    The regression hits cutscenes where START doesn't pause, so the test checks the gate itself.
  - Logic mutations, all KILLED by the unit tests:
    - ForceSkip without the request
    - no timeout in the pad poll
    - no reset in the pad poll when the setting is off
    - a hitch counting as a pause
    - hints during the skip
  - The world tick's reset-when-off is a duplicate of the pad poll's, so mutating it changes nothing (equivalent mutant).
- **S2:** timeouts are checked first, in both the world tick and the pad poll. A ClosingMenu that didn't close expires after 2 s even in a
  modal menu loop, and a later unpause can't fire it.
- **S3:** with the setting off, both hooks reset the machine (state, pending B presses, hints). Turning it back on fires nothing old.
- **S4:** a gap in the world tick counts as a pause only if it is at least 500 ms long *and* START was pressed just before it
  (within 250 ms of the last tick). A streaming hitch plus Y does nothing.
- **S5:** the cine manager pointer must be committed, readable guest memory before `+0xF8` is read. An index above 1 is logged once.
- **S6:** no hint while a request is in flight, or for the rest of a cutscene once its skip started (retail or ours).
- **S7:** A really does skip movies. Headless, the synthetic A press 1.5 s+ into `Intro.wmv` returned 2 (skipped), checked in run D.
  So "A / START  Skip" stays.
- **Pad injection** (`eatlead_pad_inject.cpp`, new): presses are ORed into the polled XINPUT_STATE at 0x820AE72C. The cutscene hook moved one
  instruction later, to 0x820AE730 (same r29/r30), so it sees injected presses like real ones. It is used by the tests
  (`eatlead_debug.pad_script`, debug only) and later by the flow features.
- Still required before merge: the Windows check in the Sonny Tang cutscene, as the review says.
