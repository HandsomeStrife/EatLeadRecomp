# Save state / resume — investigation

Sections 1–4 come from reading the game files and the SDK only; nothing was built or run for them. Section 5 is a runtime spike. "Probably" means not yet checked at runtime.

## TL;DR
- **Same-level heap restore (section 5, runtime spike): not feasible as a feature.** The memory layout is deterministic, but the game's D3D and the host GPU can't be brought back into sync. 2 of 8 restores resumed; the rest hung or crashed in D3D.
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

## 5. Same-level heap restore: runtime spike (2026-12-08)

This section is runtime work: headless Linux, null GPU, dummy audio. Code is on `spike/savestate` only:
- `port/src/eatlead_savestate.cpp` dumps and restores guest memory.
- `port/tests/savestate/` holds the scripts, the diff tool, and the run and gdb wrappers.

**Idea:** load the same level fresh to the pause menu, then write the captured run's guest memory back over it. Guest threads are never captured; the fresh run's own threads carry on.

### Verdict: **not feasible as a player feature** (a working version needs about 4–6 weeks across the SDK and the game's D3D, with an uncertain result)
- **What works:**
  - The guest-memory layout is close to deterministic.
  - A restore can be written safely.
  - In 2 of 8 tries the game resumed the captured state and played on.
- **What doesn't:** the restore runs against the game's statically linked D3D and the host GPU command processor, and fails there.
  - The two sides keep fences, ring cursors and command-buffer state that must agree.
  - No combination of "restore it" / "keep the fresh one" that I tried makes them agree reliably.
- **What it would take:** making it reliable needs new SDK hooks (GPU/CP resync, stop-the-world), D3D reverse engineering, and an audio rebuild.
- **Even then**, the player would see:
  - a full level load before every quick load;
  - saves of about 430 MB;
  - saves that break with every update of the port;
  - saves that only work on the level they were made on.

### Step 1: is the heap layout deterministic? Mostly yes.
**Setup:** two fresh runs, each loading level 1 (`maps\342be9db1b25fc10.map`) to the start checkpoint and opening the pause menu. Each dumps all committed, readable guest memory twice, 5 s apart (script `baseline.txt`).

**Layout matches:**
- Both runs have **171 regions, 429 MiB, every region at the same address and size**. The xex image and data, the 4K and 64K virtual heaps, and the physical A000/C000/E000 heaps all match.
- **Threads are identical:** all 13 guest threads have the same IDs, handles (0xF80000xx), KTHREAD and PCR addresses, stacks and TLS.
  - In 1 of the later restore runs, one worker had a different handle and context (F80000D8/0x400334F0 against F80000E0/0x40034750). Thread creation is *usually* but not always in the same order.

**Contents differ:** about 3.4 MB of bytes, in about 8.2k of 110k pages. Few of those pages changed by themselves within one run ("live"). The table compares run A with run B; "live" counts the pages that changed between A's two dumps.

| heap | size | pages that differ | live | what the differing words are |
|-|-|-|-|-|
| phys E000 (4K) | 385 MiB | 5947 | 400 | Game heap. Guest pointers to other blocks (different allocation order), floats (simulation), and tables whose high halfwords change while their low halfwords stay the same. One block, 0xF532D000–0xF575D000, differs by 2.1 MB. |
| phys A000 (64K) | 4 MiB | 386 | 38 | Render buffers: zero in one run and content in the other |
| xex data | 14 MiB | 1623 | 22 | Game globals: mostly pointers and counters. Plus the **function table** (below). |
| v4000 (64K) | 10 MiB | 169 | 75 | D3D device (0x40002080), thread contexts, small allocators |
| v0000 (4K) | 0.7 MiB | 35 | 7 | Kernel blocks at 0x3000xxxx (KTHREAD/PCR fields) |
| phys C000 (16M) | 16 MiB | 0 | 0 | |

- **Stacks** differ in 55 pages and **PCRs** in 13 pages.
- **4033 differing pages hold host-pointer-like words.** In the game heaps these are mostly false positives (random data). The real cases are listed below.
- Run-to-run differences don't block a restore by themselves, because the restore overwrites them all. What matters is state the restore *can't* write, covered in step 3.

### Step 2: does a restore resume the game? Sometimes. Mostly it hangs or crashes in D3D.

**Setup:**
- **Capture run:** walk forward 6 s, turn right, fire 3 times, pause, dump `cap` (173 regions; the walk committed 2 new regions).
- **Restore run:** load fresh to the pause menu at the start, then write `cap` back on the game thread's world tick. Then unpause, play 6 s, pause, dump `after`.
- **Measure:** the game camera's heading and pitch (camera state +0x100/+0x104, notes/kbm.md 3.2). Fresh: -174.01° / 0.00. Captured: 59.96° / 1.79.

| variant | runs | result |
|-|-|-|
| Write everything except the function table, with threads running | 1 | A worker crashes during the copy, reading a null+0x18 pointer |
| Suspend all other guest threads during the copy; skip stacks, PCRs, KTHREADs, function table | 7 | **0 playable.** The heading becomes the captured one, then: 3× the D3D watchdog thread (0x8228B498) calls guest address 0; 4× the game thread hangs in D3D's GPU wait (below). Also skipping the A000 heap: same hang. |
| Also keep the fresh run's D3D device struct (0x40002080–0x40007600) and GPU block (0xFF82F000–0xFF853000: the RPTR/fence write-backs, the 128K primary ring) | 8 | **2 resumed and played** (rest7, plus one under gdb). 5 hung; 1 crashed in the D3D watchdog. |
| Also raise the fresh device's next fence (dev+0x2A9C) to the captured one | 3 | 0. 2 watchdog null calls; 1 hang waiting for fence 0xCE1F, which is never emitted. |
| Restore the device too, but keep the fresh ring contents, RPTR page and ring write index (dev+0x2ACC) | 3 | 0. All 3 crash. |

**The 2 good runs:**
- The camera heading stays at the captured 59.96° / 1.79 through 6 s of unpaused play.
- The game pauses and unpauses, dumps, and quits cleanly.
- The words the capture changed (equal in two fresh runs, different in the capture) mostly still hold the captured value after those 6 s; few revert to fresh values:

| heap | words changed by playing | kept captured value | back to fresh value | changed again |
|-|-|-|-|-|
| phys A000 | 615,868 | 537,036 | 3,362 | 75,470 |
| phys E000 | 127,186 | 52,960 | 1,951 | 72,275 |
| v4000 | 23,197 | 10,274 | 6,423 (incl. the device kept fresh) | 6,500 |
| xex | 282 | 241 | 15 | 26 |

  "Changed again" is the world moving on during the 6 s. Position, ammo, health and enemy state were not individually checked: their addresses are unknown and headless runs have no picture. So "resumed" here means the camera and the memory, not something a player saw.

**Why it hangs.** The game thread hangs in the D3D GPU wait loop `0x8226DA18`. It is called from D3D Swap at `0x822765C0`/`0x82276B54`, and from `0x8227A270`.
- The loop spins on the `mr r31,r31` yield idiom and compares a fence it waits for with the GPU's write-back word, via `dev+0x2A90` → 0xFF830000.
- The fence counters run independently in each run: the fresh device is at about 0xA6E7, the capture at 0xCE1F.
- So whichever half is kept, the other half waits on the wrong fence:
  - restored resources waited on 0xCBA8 with the fresh device kept;
  - the restored device waited on fresh write-backs it never gets.

**Where the crashes are.**
- The D3D watchdog thread (`0x8228B498`) re-presents after a 30 ms timeout (notes/60fps.md). It runs D3D Swap on whichever mix of device and resource state it finds and calls a null callback.
- Game workers (`0x822DDED0`) read null+0x18 / null+0x308.
- These crashes depend on timing. Runs under gdb hang instead.

**How the hang was diagnosed.** A host watchdog in the spike reads the stuck thread's PPC context through the PCR's `host_stash` and walks its guest stack. `ptrace_scope` is 1, so gdb only works with the game as its child (`run_gdb.sh`).

### Step 3: state outside guest memory that must match

Found by reading the SDK (`sdk-main2`, file:line in the session notes) and checked against the runs above.

| state | where it lives | after a restore | can it be rebuilt or avoided? |
|-|-|-|-|
| **Function table** (0x82690000–0x82DB0000) | Guest memory, but holds **raw host function pointers** (PIE, they differ per run: 0x590e…) | Restoring it means wild indirect calls | **Avoid:** never restore it. It is the only bulk host-pointer data in guest memory. |
| Guest stacks, PCR (`host_stash` = host pointer), KTHREAD (suspend count, list links) | Guest memory, but owned by the fresh run's host threads | Must stay fresh | **Avoid** (skip). Works because thread layout is deterministic (13/13 the same, with 1 exception in about 20 runs). |
| Thread state (host call stacks, registers) | Host | The fresh run's workers resume mid-loop against new memory | **Avoid,** partly: suspend everything (`KernelThread::Suspend`) and restore only when workers are idle in waits. Waits re-check for a stop before returning, so this is safe. The D3D watchdog and a worker still crash: there is no common quiet point. |
| **Kernel objects and handles** | Host table; handles `0xF8000000 + slot*4` from a rolling free-slot scan; events/mutants/timers are host objects mirrored by guest address, whose guest `signal_state` is read only when the mirror is created | Restored handles must name the same objects. A restored event's signal state is ignored. | **Rebuild:** handles match only while creation order matches. A real feature needs a handle remap and a resync of every guest dispatcher object (`ForgetAddress`). Several days of SDK work. |
| **GPU command processor** (read pointer, ring base, write-back addresses) | Host (`command_processor.cpp`, private) | Disagrees with the restored D3D device: **the hang** | **Rebuild:** needs a new SDK API to set the CP read pointer and the write-backs. Plus D3D reverse engineering to restore at a point where the device's command buffer is empty and the GPU idle (same point in both runs: after D3D Swap and a block-until-idle). The spike's 5 variants show patching single fields isn't enough. **The main blocker.** |
| GPU caches, EDRAM, render targets (D3D12) | Host, keyed by guest physical address | Stale textures and render targets until rewritten | **Rebuild:** `InvalidateGPUMemory()` + `ClearCaches()`. EDRAM content is lost, so expect one bad frame. Not tested: headless runs on the null GPU. A D3D12 run on Dan's PC would only add problems on top of the hang, so I didn't take the lock. |
| **Audio** (XMA contexts, render clients) | Context data in guest memory; allocation bitmap, enabled flags, ffmpeg decoder state on the host | Double allocation or dead voices | **Rebuild** from the restored context array, and reset the decoders. About 2–3 days. Not observable headless (dummy audio). |
| Streaming and files (handles, positions, overlapped I/O) | Host | A stream open in the capture doesn't exist in the fresh run | **Avoid:** require no I/O in flight and the same level, and restore only at the pause menu. A level that streamed more data (the 2 extra regions, 4 MiB, the capture committed while walking) loses that data. |
| Heap metadata (page tables, KernelPool, workspace, TLSF control) | Host (TLSF keeps host pointers to `mapping_base_`) | Pages the capture committed are missing in the fresh run (here 1184 pages) | **Rebuild:** commit the missing regions before writing. TLSF stays valid while `mapping_base_` is the same. |
| Time (guest ticks, `KeQuerySystemTime`) | Host clock from 0 at boot | Restored timestamps run ahead or behind | **Rebuild:** offset the guest clock. Small. |
| Script VM, game objects, AI, physics | Guest memory | Restored | Nothing needed. |

### What a working version would take
1. **SDK work (about 2 weeks):**
   - a stop-the-world that waits for all threads to be parked;
   - a CP resync (read pointer, write-backs);
   - cache invalidation;
   - committing missing regions;
   - a clock offset;
   - an XMA context rebuild;
   - a handle table check and remap.
2. **D3D work (1–2 weeks):** a restore point at a D3D-idle moment that is the same in both runs, and a decoded device struct (fences 0x2A9C/0x2AB0, ring write index 0x2ACC, command-buffer cursor 0x2AE8, ...).
3. **Testing (1–2 weeks):** every level, D3D12 and Vulkan, audio, saves across loads.
4. **Shipping:** a per-level fresh load before each quick load (a few seconds), and about 430 MB per save, or about 50–100 MB compressed (an estimate, not measured).

Saves are only valid for the exact build: function addresses, layout and SDK version. Every update of the port breaks them.

**Recommendation:** don't build it. Use resume on launch (section 3). If a mid-level save is still wanted, use section 2's Option A or B.

### Reproduce
```
cmake --build port/out/build/linux-amd64 --config Release   # spike/savestate
cd port/tests/savestate
./run.sh baseA baseline <dir>/A ; ./run.sh baseB baseline <dir>/B
diff_dumps.py <dir>/A/paused1.bin <dir>/B/paused1.bin <dir>/A/paused2.bin
./run.sh cap capture <dir>/C
SS_EXTRA="--eatlead_savestate.restore_skip_ranges=40002080-40007600,ff82f000-ff853000" ./run.sh r restore <dir>/C
```
Dumps contain game memory. They stay in the scratchpad and are never committed.

## Effort / risk summary
| Feature | Effort | Risk |
|---|---|---|
| Resume on launch (native load path) | 1–2 days + logging pass | Low |
| "Save now" via native op into a spare slot (respawns at last marker) | 2–3 days | Medium-high (world/flag mismatch) |
| Save now + sidecar warp | ~1 week | High |
| Emulator-style snapshot | weeks, likely abandoned | Very high |
| Same-level heap restore (section 5, tested) | ~4–6 weeks (SDK + D3D) | Very high: 2 of 8 restores resumed in the spike |

## Next steps
1. Add log-only hooks on `0x82235138` (op/params), `0x820E1A70`/`0x820E1C38` (file names, sizes), and the `gcDoLoadMap` execute. They can share the menu-quit logging build.
2. Have Dan: start a new game, reach a checkpoint ("autosave" icon), quit, then Continue.
3. From the log, write the resume-on-launch hook.
