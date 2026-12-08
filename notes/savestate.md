# Save state / resume — investigation (read-only, static analysis only)

This comes from reading the game files and the SDK only. Nothing was built or run. "Probably" means not yet checked at runtime.

## TL;DR
- **A true emulator-style snapshot is not viable.** That means a snapshot of a running level, or any snapshot at all with today's SDK.
- **The game's own checkpoint save is the way to build this.** It is small and data-driven: script variables, the map, and a checkpoint index. Loading reloads the map and replays the level script from that checkpoint marker.
- **"Quick save anywhere" can't be done properly with the native save.** The save records which checkpoint you reached, not where you are. Saving "now" mid-encounter would put you back at the last checkpoint marker. An approximation is to warp the player back to the saved position after the normal load: medium effort and risky.
- **"Resume on launch" is cheap and safe.** Drive the game's own Continue / Load path at boot. Effort: about 1–2 days, plus a logging pass.

## 1. How Eat Lead saves

### Storage
- XContent saved-game package (content type 1), mounted as `save:`. The XCONTENT_DATA is built at `0x82447C08` (0x134 bytes) by mount op `0x820E1878`.
- File name `Save%i.sav` (format string `0x8200A6C4`). Paths: `save:\%s\%s` and `save:\*.sav`.
- On the PC (ReXGlue `ContentManager`) it lives at `{app.user_root}/<XUID>/<TitleID>/00000001/<package>/SaveN.sav`. On Windows `user_root` is under `D:\matt-hazard\run\` (windows.md).
- The profile is a separate file (the `GS_Profile_*` groups): unlocks, achievements, options.

### File format
```
u32 magic/version   (record +0x14, checked on read; a mismatch gives error state 7)
u8  blob[size]      (record +0x18 ptr, +0x1C size)
```
- There is no native structure inside: the blob is the raw buffer of a script save-game slot.

### Native functions
- **Save manager singleton:** `0x824FE830`, getter `0x82171778`.
  - Its data buffer is at mgr+0x24, around 0x68000 bytes at most.
  - The file record is at mgr+0x68024.
  - The name is at mgr+0x6804C.
  - The slot index is at mgr+0x682F8.
- **Device I/O function table** at `0x8207A000`:
  - `0x820E1818`
  - mount `0x820E1878`
  - write `0x820E1A70` (CreateFile CREATE_ALWAYS, then the header and the blob)
  - read `0x820E1C38` (OPEN_EXISTING, check the magic, read the blob)
  - delete/close `0x820E1E08`
  - exists `0x820E1F40`
  - `0x820E1FC8`
  - enumerate `0x820E20E8`
- **Worker:** the I/O runs on a background save worker, dispatched by `0x82203900`. That fits the script flags `NeedBackgroundSaveOp` and `NeedWaitSaveOp`.
- **Error/state word:** `0x8244DDA4`. 0 means OK.
- **Minimum message time:** 1.0 s, from `0x8216C8C0` (see qol-flow.md).
- **Save game descriptor:** `[0x824FA3B0]+0x1880` (gcSaveGame). Its arrays:
  - +0x54 slot defs
  - +0x5C slot info (stride 0x38)
  - +0x64 loaded flags
  - +0x68 per-slot data buffers
- **Save path:**
  - Write a save: `0x821760F8` and `0x821CFE38`. `0x8219F1B0`/`0x8219F600` build the slot. They copy the slot buffer into mgr+0x24, add the map info from `[0x824FA3C4]+0x30/+0x34/+0x309`, and make the display name.
  - Read a save: `0x82176380`. The blob is memcpy'd back into the slot buffer (mgr+0x24 → `sg+0x68[slot]`) and the loaded flag is set.

### Script interface
- `gcDoSaveGameOp`: vtable `0x8200B6F0`, `Execute` at `0x82235138`, op at +0x0C, params at +0x10..+0x1C.
- The op enum is decoded through the jump table `0x82008B00`. 23 ops:

| op | handler | probably |
|---|---|---|
| 0 / 1 | `0x82175E48` / `0x82175EF8` | slot select / query |
| 2,14,15,16 | `0x822326F0(obj,1,a,b)` | profile load/save variants |
| 3 | `0x8217B618` | |
| 4 / 5 | `0x8219F1B0(sg,p,0/1)` | **game save** (5 = with checkpoint capture) |
| 6 | `0x821761E8` | set up the slot file name `Save<n>.sav` |
| 7 / 11 | `0x82176DC0(sg,p,0/1)` | |
| 8 / 9 / 13 | `0x82176430` / `0x821767E0` / `0x821769E0` | enumerate / delete / ... |
| 10 | `0x8216A228` | |
| 17 / 18 | `0x821796B8` / `0x821CEC30` on `[0x824FA3C4]` | **checkpoint reset / restore by index** |
| 19 | byte `0x824110B6` | |
| 20 / 21 / 22 | `0x82177088` / `0x82232648` / `0x820AF340` | |

- The game-facing events are `OnGameCanSave`, `OnGameSaved`, `OnGameRestored` and `OnProfileReset`.

### What a checkpoint captures
This is script-level, from the `.gam`:
- `Checkpoint_Save`, `General_CheckpointCapture` and `General_CheckpointRestore`.
- Variables `LastCheckpointSaved/Restored`, `MapLastSaved`, `SaveAtEnd`, `RestoreOnLoad`.
- Param doc: "Param2 - Do checkpoint capture/restore".

What gets restored:
- The map, the checkpoint index, and the script variables in the save groups: weapons/ammo (`GS_*` style groups), story flags and upgrades.
- Health is **not** kept: the script forces full health on restore ("Health less than max during checkpoint restore -- forcing full health. Checkpoints should NEVER be placed near hazards").
- The script refuses to save while dead ("Don't save if dead", with an override param).
- Saves only happen at placed save triggers. The pause-menu "All unsaved data will be lost" text confirms this.

## 2. Quick save anywhere
- **Option A: fire the native save at an arbitrary moment.** Call op 4/5 from a hook, at a safe moment: alive, not in a cinematic (cine controller idle), no save op in flight (`0x8244DDA4`==0, worker idle).
  - The file is valid, but it records `LastCheckpointSaved` = the last *placed* checkpoint.
  - So on load you respawn at that marker, with the ammo and weapons as they were at save time.
  - Enemies, doors and scripted encounters between the marker and your position reset. Encounter scripts that already completed may have set flags that don't match the world, which risks soft-locks (e.g. "encounter done" but the doors are closed).
  - Effort 2–3 days. **Medium-high risk.** It also overwrites the player's real checkpoint save, so it must use a separate slot (op 6 picks `Save<n>.sav`).
- **Option B: same as A, plus our own sidecar file.** The sidecar stores the player transform, health, and the camera heading/pitch. After `OnGameRestored`, warp there (`gcDoPlayerWarp` exists natively).
  - Enemies are still back at the checkpoint state, so this is "teleport ahead with the encounter respawned behind/around you".
  - Effort about 1 week plus testing. Only worth doing with enemy state, which we can't serialise.
- **Recommendation:** don't build quick save. Provide **"save at last checkpoint" plus "resume"**, which is what the game supports.
  - If quick save is still wanted, do Option A only when there are no live AI and no active encounter. That needs the encounter manager decoded first.

## 3. Resume on launch (recommended, pairs with feature/skips)
- After the intro skip, at the title screen, auto-run the same flow the main-menu **Load/Continue** uses: profile load, then save-game load (`SaveGameLoad`, `RestoreOnLoad`), then `gcDoLoadMap(MapLastSaved)`, then checkpoint restore.
- Doing it through script/UI (simulate the menu path, or call the script function the button runs) keeps the device-select and profile prompts working.
- Native shortcuts are possible but skip the profile UI state.
- **Needs one logging pass first** (it fits the menu-quit.md step-2 hooks): log `gcDoSaveGameOp::Execute` op numbers and `gcDoLoadMap` while Dan presses Continue. That pins the exact op sequence and the script function to call.
- Config: `eatlead.resume_on_launch` (off by default), with a hold-Shift/Back-at-boot bypass.
- If there's no save, fall through to the normal menu.
- **Effort:** about 1–2 days after the logging pass. **Risk: low.** It uses only the game's own load path. The worst case is landing at the main menu.

### 3.1 Logging pass (2026-12-08, headless, feature/resume-on-launch)
Hooks on `gcDoSaveGameOp::Execute` `0x82235138` (op at +0x0C) and `gcDoLoadMap::Execute` `0x82183918`, with every dialog Show
logged. `gcDoLoadMap` is class id 0xB2, factory `0x821AD3F0` (found from its registration call at `0x821AD4EC`), vtable `0x8200AFB0`,
0x38 bytes; Execute is slot 13. `eatlead_resume.debug_log` keeps these hooks' log lines. The seeded save is a level 1 save written by a
headless new game (flow_suite.sh G); it names its map at offset 8 (`342be9db1b25fc10`).

| Step | Seeded save | Fresh profile | Damaged save (random bytes, or cut to 100 bytes) |
|-|-|-|-|
| Boot | op 12, then op 19 at the splash | same | same |
| START on the title | op 12, `DG_AutosaveMessage`, `DG_MainMenu` | same | same |
| A on the first menu item | `DG_MemCardWait`, op 13, **op 3** | `DG_MemCardWait`, op 13, **op 14** (`save:\Profile1` not found) | op 13, op 3 |
| A again | **`DG_YesNo`** ("load the saved data?") | **`DG_Difficulty`** (New Game) | `DG_YesNo` |
| A (YES) | `DG_YesNo` shown again, op 6, op 1, the saved map opens 0.25 s later, then the checkpoint (a tutorial card here) | `gcDoLoadMap` (the new-game map) | op 6, op 1, **then nothing**: no map, no error dialog |

- **Continue never runs `gcDoLoadMap`.** The saved map is loaded by the save ops (op 6 sets up `Save<n>.sav`, op 1 reads it). Only New
  Game uses `gcDoLoadMap`.
- The first menu item branches on the profile: with a profile that has a save (op 3) the next A asks to load it; with a new profile
  (op 14) the next A opens New Game's difficulty screen. So the walk must never press past op 14.
- A damaged save is accepted by YES and then nothing happens: the main menu stays up with its first item selected and still
  answers. A asks again to load the save (`DG_YesNo`, without op 13: the profile check already ran), and YES tries again.

### 3.2 As built (`eatlead_resume.cpp`, `eatlead_resume_logic.h`)
- `eatlead.resume_on_launch` (off by default, applies at the next start). Debug: `eatlead_resume.debug_log`.
- **It walks the game's own menu** with presses through `eatlead_pad_inject`, and only presses the next button once the game has shown
  what the table says comes first: the title (front end map loaded, game paused) → START; `DG_MainMenu` → A; op 13 then op 3 → A;
  `DG_YesNo` → A (YES is the default); a map other than the front end opens → done ("resumed"). It waits 1.5 s on each screen first,
  because a press while a screen animates in is lost. START is pressed again every 3 s while the title still holds the game, three
  times at most.
- **It stops ("gave up") with nothing more pressed** on anything else: op 14 (a new profile), save ops out of order, a dialog other than
  the storage card after the first A, anything but `DG_YesNo` for the load prompt, a dialog after YES other than the prompt again, the
  storage card or the loading screen, or a step that takes too long (8 s, or 15 s for the map after YES). After YES the game has
  already taken over, so the worst case is the main menu (a damaged save).
- **It never starts** when the setting is off, when no `Save*.sav` exists under `<user_root>/<profile>/445007EB/`, or when Shift
  (keyboard) or BACK (any pad) is held before it presses START. It **cancels** when the player does anything: a button, a stick
  pushed past a quarter or a trigger past the XInput threshold (`IsPlayerInput`; a pad filter sees the player's input, the walk's own
  presses go in after the filters). Keys count too: kbm merges them into pad 0 before this filter.
- Dialog names come from `eatlead_dialog_ops` and each op's own text (vtable slot 0x60), map opens from `game_state::AddMapCallback`.
- **Review follow-ups (notes/review-flow.md RL1, RL2; fix/resume-rl1-rl2):**
  - RL1: a stick push on the load prompt moved its cursor to NO and the walk then answered NO; sticks and triggers now cancel it like
    buttons. After YES, a timeout without op 6 is logged as "the prompt closed without loading (NO?)", not as a damaged save.
  - RL2: save ops on the main menu before the walk's first A now end it (the game acted without us), and a dialog other than the
    prompt, the storage card or the loading screen ends it while the load prompt settles too, not only after YES.
  - The suite gains P (the save without its profile file: the walk stops at op 14 on the real game, no New Game) and Y (a stick push
    on the load prompt: cancelled, the prompt is never answered by the walk).
  - RL3: the first version's commit message said 25 suite checks; it had 24. With P and Y it has 32.
  - **Open (RL4):** with a damaged *profile* file the game shows its own corrupt-data message (`DG_SystemUIHandler`) after the first
    A; the walk gives up there and presses nothing. Headless auto-answers it and the game then rewrites the profile and the save.
    What that message says and what its default answer is needs one look on Windows before the setting is ever on by default.
- **Tests:** `port/tests/resume_logic_test.cpp` (the walk, off / no save / bypass / cancel, a new profile stops before New Game, a
  damaged save gives up and presses nothing more, unexpected screens, timeouts and START retries; ten mutations of its guards all
  fail it). `port/tests/headless/resume_suite.sh` runs V O N C T B S on the real game: see port/tests/README.md.

## 4. True snapshot feasibility
- Guest threads are real host threads running recompiled C++. Their PPC register state and call stacks live in **host** stack frames (`thread_local` KernelThread, fibers in `kernel_thread.cpp`).
- Even at the loading screen, the save worker (`0x82203900`), audio, streaming and the GPU command processor threads are mid-call.
- Guest memory (about 512 MB) plus the GPU/shader caches could be dumped. But resuming needs every thread rebuilt at the same host call depth, and that is impossible without an interpreter fallback.
- The SDK has no snapshot support (grep: none).
- **Restricted variant:** restore at boot, before any title threads exist, with a "boot from snapshot" image. That is still unsafe:
  - kernel objects (handles, events, XContent mounts, file handles)
  - host GPU resources
  - SDL/audio state
- All of those are outside guest memory. Weeks of work with an uncertain result. **Not recommended.**

## Effort / risk summary
| Feature | Effort | Risk |
|---|---|---|
| Resume on launch (native load path) | 1–2 days + logging pass | Low |
| "Save now" via native op into a spare slot (respawns at last marker) | 2–3 days | Medium-high (world/flag mismatch) |
| Save now + sidecar warp | ~1 week | High |
| Emulator-style snapshot | weeks, likely abandoned | Very high |

## Next steps
1. Add log-only hooks on `0x82235138` (op/params), `0x820E1A70`/`0x820E1C38` (file names, sizes), and the `gcDoLoadMap` execute. They can share the menu-quit logging build.
2. Have Dan: start a new game, reach a checkpoint ("autosave" icon), quit, then Continue.
3. From the log, write the resume-on-launch hook.
