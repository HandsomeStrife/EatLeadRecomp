# Review: feature/kbm at 40deca6 (2026-12-07)

**Scope:**
- **Commits:** `dbc29e9..40deca6`: injection, bindings, device switching, stick aim, raw aim, the
  zoom-transition carry, and the phase 4 button-prompt sheet.
- **Code:**
  - `port/src/eatlead_kbm.cpp` and `eatlead_kbm_logic.h`
  - `port/src/eatlead_glyphs.cpp` and `eatlead_glyph_sheet.cpp`
  - `port/tests/`
- **Design:** `notes/kbm.md`.
- **Method:**
  - Read every hook against `notes/kbm.md`.
  - Checked the call graph in the generated code (the copy in the skips worktree, read only).
  - Checked the SDK in `tools/rexglue-sdk` and `sdk-depthbias`.
  - Ran `port/tests/run_tests.sh` with clang-20 on a `git archive` export in this session's
    scratchpad (`kbm/`): **kbm_logic_test and glyph_sheet_test both pass.**
  - Ran 19 mutations and three probes against the logic header.
- **Untouched:** the kbm worktree (a session is active there) and Dan's PC.
- **Not run:** the game. Findings marked PLAUSIBLE need one short check on the PC.

## What I checked and found sound

### The icon-sheet write guard is sound
- `Classify` compares all 0x55000 replaced bytes against the disc's original, or against exactly
  what was last written to that copy.
- `ShouldWrite` refuses anything else, and also skips a copy that already holds the wanted sheet.
- So a write can only land on memory that holds, byte for byte, one of the two sheets.
- W1 to W4 are all killed (writing over other memory, comparing only 64 bytes, not recognising our
  own sheet, rewriting needlessly). See the residual race in B5.

### Scanning guest memory is safe
- `MemoryView::TryTranslateVirtual` checks that each page is committed and readable (SDK
  `memory_view.h:59`). `GetReadOnlySpan` and `CopyTo` check the range.
- Copies of the same physical memory seen through the `0xA0000000` and `0xE0000000` views are
  deduplicated by physical address. `PhysicalOf` handles the `0xE0000000` view's +0x1000 offset.
- Writes go through `GuestMemory::CopyTo`, so the GPU's write watch re-uploads the texture.
- The tail and mips above 0x55000 are never written.

### Input elements
- The stick-aim element writes go to the static table at `0x824BACD0`, pad 0 only.

### Keys are never stale, and keyboard-only play works
- PollAllPads (`0x820AE700`) is called only from InputUpdate (`0x820EEE20`), which is called only
  from InputTick (`0x821116B0`). So the key frame built in InputTick is always the current frame's
  when the pads are read.
- With no pad connected, the SDK's `IdlePad` (`src/hid/idle_pad.cpp`) makes user 0 read as
  connected. The `ctx.r3 == 0` check therefore still lets keys through for players with no pad.

### Frame-rate independence
- **Raw aim** applies each frame's accumulated counts once, as a displacement with no time term.
  So the turn per count is the same at 30 and 60 fps.
- **Stick aim** divides by `ticks / 600`. K13 (dropping that term) is killed by the 30/60 fps
  test.
- **The carry window** is time-based (1.5 s). Its "settled" test is in frames, which is
  harmless.

### Device switching
- The switch state is behind `g_switch_mutex`. The UI thread, the pad hook and InputTick all take
  it.
- The frame is handed over under `g_frame_mutex`, and the aim-assist hook reads an atomic.
- The hysteresis works both ways (K7 and K8 killed), and a resting stick is not counted as pad
  use (K9 killed).

### Settings that work as described
`mode`, `aim`, `sensitivity`, `zoom_sensitivity`, `stick_turn_rate`, `aim_assist`, `walk_scale`,
`shift`/`ctrl`/`alt` (including `none` and the trigger names), `prompt_icons`, `prompt_font`
(read at title launch, so it really does need a restart), and the debug switches. The exception is
`invert_y` (B2).

## Findings

**B1. Medium, PLAUSIBLE: raw aim writes the camera state whenever InputTick runs, not only in
gameplay.**
- **Where:** `eatlead_kbm.cpp:585` (`ApplyRawAim`) and `:489` (`CameraState`).
- The write runs every InputTick while KBM is active and the mouse moved. InputTick also runs
  inside PlayMovie (`0x8225D958` calls it; see the callers in the generated code) and very
  probably in the pause menu: the skips logs show the world tick running while paused.
- **The only checks** on the target:
  - `[0x824FA410] != 0`
  - the stack index is between 1 and 16
  - nothing checks that the gameplay camera script is running
  - nothing checks that the block is committed
- **Scenarios:**
  1. **Paused:** the player moves the mouse in the pause menu, which is natural because the
     pointer is locked. Each frame's motion goes into `+0x100/+0x110`. Phase 0 proved such writes
     persist, so the view has turned when play resumes.
  2. **In-engine cutscene or movie:** if the cinematic pushes a state onto the main camera's stack,
     mouse motion is written into the cinematic state.
  3. **Level teardown:** if `[0x824FA410]` outlives its camera object, 16 bytes a frame go into
     freed and possibly reused memory. This is the same class as the skips S5 finding, but a
     write, not a read.
- **Fix:**
  - Write only when the gameplay camera script ran since the last write. The hook at
    `sub_822597E0` already sees var 26 being read; count it always, not only when `debug_log` is
    on. Treat "no var-26 read since the last InputTick" as "not in gameplay".
  - Drop the frame's motion in that case, rather than saving it up.
  - Also check that the state block is committed and writable
    (`TryTranslateVirtual(…, kMemoryProtectWrite)`).
- **PC check (2 minutes):** pause, move the mouse in circles, then unpause. The heading should not
  have changed.

**B2. Low/Medium: `invert_y` doesn't do what its text says in raw aim (the default).**
- **What the text says:** "applied on top of the game's Invert Aim Pitch option".
- **What happens:**
  - Raw aim writes pitch directly (`MouseToTurn`), bypassing the stick input that the game's
    invert applies to.
  - So with the game's own Invert Aim Pitch on, the mouse is **not** inverted in raw mode, and
    `invert_y` is the only invert there is.
  - In stick mode the text is right.
- **Fix:** read the game's invert option and apply it in raw mode, as `notes/kbm.md` §4 says
  (`CameraInvertPitch`). Or change the text to "Raw aim ignores the game's Invert Aim Pitch; use
  this instead".

**B3. Low: the zoom carry banks motion that the game's pitch clamp ate, and the 1.5 s bound
survives mutation.**
- **What I ran:** probes against `TransitionCarry` (`scratchpad/kbm/probe_carry*.cpp`) that mirror
  `ApplyRawAim`.
  - The game was modelled as a 60%-a-frame blend back to its own target for 30 frames, plus a
    clamp at +50° that runs after our write.
  - The player moved the mouse up 1° a frame for 20 frames, then down 1° a frame for 40 frames.
- **Bounded? Yes.**
  - The view never goes past the clamp, because the clamp runs after the write.
  - The carry stops at the 1.5 s window or the 89° stop.
  - Outside a window nothing is carried.
  - With no transition, the window closes after 3 still frames (the K3 test covers that).
- **Does it fight the limits? Yes, a little.**
  - The internal written pitch climbs to 85° while the view sits at 50°, because each frame the
    carry re-adds what the clamp took.
  - When the player reverses, the view stays at the clamp for about 6 more frames, then follows.
  - The final angle is 23.7°, against 14.3° without the carry: about 9° of the downward pull was
    spent paying back the banked overshoot.
  - It is aim lag at a limit during zoom, not drift. It does not build up outside the window.
- **K4 survives:** no test covers "the window ends at 1.5 s even while the game keeps pulling".
  That bound is the only thing that ends the banking against a clamp, because the window never
  settles while the player pushes into it.
- **Fix:**
  - Add a K4 test: constant pull, and the carry stops after 1.5 s.
  - To stop the banking, cap the carry at this frame's turn plus the previous frame's *turn*, not
    the previous frame's *added* amount (which includes earlier carry). The chain then can't grow
    beyond about two frames of mouse motion.

**B4. Low, PLAUSIBLE: two caches are keyed by guest op address and never invalidated.**
- **Where:** `g_constant_kinds` (`eatlead_kbm.cpp:934`, "is this an aim-assist constant") and
  `g_op_is_layout` (`eatlead_glyphs.cpp:403`, "is this the Controller Layout dialog op").
- **Scenario:** a level load frees and reuses the memory of a script op that was classified as aim
  assist. While KBM is active, a different float constant at that address then reads as 0.
  - That constant could be a camera speed or a timer.
  - The opposite case leaves aim assist on.
- **Likelihood:** low if the camera constants live only in the global `.gam`, which stays loaded.
  Not verified for region scripts.
- **Fix:** clear both maps on a level load. Or key them by something stable that the op holds (the
  constant's name pointer or ID) as well as its address.

**B5. Low: a race between the classify and the write on the icon sheet, and the scan runs even
when prompts are off.**
- **The race:** `Apply` classifies the copy (a 340 KB compare), then calls `CopyTo` on the game
  thread.
  - A guest loader thread re-using that memory during a level load could start writing between the
    two, and our sheet would then overwrite its first bytes.
  - The window is microseconds, and only matters in a load that reuses the texture's memory.
  - **Fix:** re-check a cheap fingerprint (first and last 4 KB) right before `CopyTo`. Better,
    only write on a frame where no level load is in progress.
- **The scan cost:** `Tick` scans 16 MB of address space every frame until a copy is found, even
  with `prompt_icons=false` or `mode=pad`, where nothing will be written.
  - **Fix:** skip the scan when nothing is wanted and nothing was ever written.

**B6. Low: gentle pad aiming can be locked out by a mouse bump.**
- **Where:** `IsPadActive` counts only a stick deflection over 25%.
- **Scenario (auto mode):**
  1. A pad player aims slowly at under 25% deflection and nudges the mouse 4 px.
  2. KBM takes over: the pointer locks, and raw aim writes 0 to the right-stick elements
     (`ApplyStickAim`).
  3. The pad's gentle aim is dead until a button is pressed or a stick passes 25%.
- **Fix:** count a *change* in stick position (say 10%) as pad use, not only the absolute
  position.

**B7. Info:**
- **Stick mode caps turn speed:** it saturates at `stick_turn_rate` (55°/s by default), so faster
  flicks are clipped. Fine as the fallback, but worth one line in the setting's text.
- **The pointer is locked in menus too:** it locks whenever KBM is active. `notes/kbm.md` §6 says
  gameplay only. That's harmless with keyboard menus, but the notes and the code disagree.
- **Packet number:** `OnPadState` adds a running bump to the real packet number. That only breaks
  if the game compares packets for order rather than equality. Noted, not a defect.
- **Aim-assist zeroing** has never been seen firing (`notes/kbm.md` §3.2). The suppression is right
  if those constants are read, but the setting's effect hasn't been seen.

## Verdict: feature/kbm - **merge after fixes**

- **Core logic:** the input merge, device switch, aim maths and prompt-sheet guard are carefully
  built and well tested. 18 of 19 mutations are killed, and the sheet write is guarded exactly.
- **Before merging:**
  - **B1:** gate the camera write on "the gameplay camera ran", and check the block is committed.
    It's small, and it closes the pause, cutscene and freed-memory cases together. Do the
    2-minute pause check on the PC after.
  - **B2:** apply the game's invert option in raw aim, or correct the setting's text.
- **Soon after:** B3 (the K4 test and the tighter cap), B4 (invalidate the caches on a level load),
  and the B5 scan skip.
- After the B1 fix, re-review the gate itself. It is a guard on the normal path: if it's wrong,
  mouse aim stops working in gameplay. It needs a test, and a log line when it blocks.

## Mutation log (scratch export only, all restored)

| # | Mutation | Result |
|-|-|-|
| K1 | carry not capped at what was written | KILLED |
| K2 | carry ignores direction | KILLED |
| K3 | window never settles | KILLED |
| K4 | no 1.5 s bound on the window | **SURVIVED** (B3) |
| K5 | carry outside a window | KILLED |
| K6 | heading wrap not applied in the carry | KILLED |
| K7 | no hysteresis, switching to KBM | KILLED |
| K8 | no hysteresis, switching to the pad | KILLED |
| K9 | stick noise counts as pad use | KILLED |
| K10 | 89° pitch stop removed | KILLED |
| K11 | keys always replace the left stick | KILLED |
| K12 | aim assist suppressed even with `aim_assist=true` | KILLED |
| K13 | stick aim ignores frame time | KILLED |
| K14 | zoom sensitivity ignored | KILLED |
| K15 | diagonals not normalised | KILLED |
| W1 | `ShouldWrite` writes over other memory | KILLED |
| W2 | sheet compare only 64 bytes | KILLED |
| W3 | our own sheet not recognised | KILLED |
| W4 | rewrite when already there | KILLED |

- **Not mutation-testable here:** the hook-side guards in `eatlead_kbm.cpp` and
  `eatlead_glyphs.cpp` (`CameraState`'s bounds, `Apply`'s erase on `kOther`, the `UiAllowsInput`
  gate). They need the SDK and the game. That's why B1's fix should move its decision into the
  logic header, where it can be tested.
- **Scripts:** `mut_kbm.py` and `kbm/probe_carry{,2,3}.cpp` in this session's scratchpad.

---

## Re-review: PR #3, feature/kbm at 5598201 (2026-12-08)

**Scope:**
- `e8cb7fc`: the review fixes for B1 to B7, plus the merge of feature/autoplay
- `efb32b1`: merges autoplay's sink fix
- `655e998`: prompts through the asset table, Controller Layout close, clean shutdown
- `5598201`: logging and notes

**Method:** a scratch export. `run_tests.sh`: kbm_logic, glyph_sheet, autoplay_script and
frame_capture, **all pass**. 3 mutations of my own. Dan's PC not touched.

### B1: fixed
- **The gate:**
  - Raw aim writes the camera only when `ShouldWriteCamera(kbm_active, raw_aim,
    gameplay_camera_ran)` passes.
  - The signal is `GameplayCameraGate`: the main camera's read of variable 26 (the current
    heading), counted in the existing `sub_822597E0` hook and taken once per InputTick.
  - The pause menu, movies, loading and cutscenes have no player camera, so they write nothing,
    and their mouse motion is dropped rather than saved up.
- **Memory:** the state block is checked writable at +0x100 and +0x117 (`TryTranslateVirtual`
  with `kMemoryProtectWrite`) before any write.
- **The pointer** is locked only within 500 ms of gameplay. Menus, pause and movies get a free
  pointer, which also settles the old B7 note.
- **Tests:** G1 (gate ignored) and G2 (`TakeFrame` never resets) are both killed, by "paused frames
  never write the camera" and "the view has not turned after a pause with the mouse moving".
- The PC pause check passed, per the author.
- **Small leftover:** `CameraState()` still reads `[0x824FA410]` and the stack index without a
  check, every frame. That covers `record_state` in `BuildFrame`, so debug or not. It's a read
  only, and the guest heap stays mapped, but routing it through the same `TryTranslateVirtual`
  check would make every access consistent.

### B2: fixed
- `invert_y` now says: "Raw aim ignores the game's Invert Aim Pitch option, so use this; with
  stick aim it applies on top of the game's option". Accurate.
- **Also fixed in passing:**
  - B4: the constant cache is now keyed by the op's first 0x48 bytes too, so reused memory is
    classified again.
  - B6: `IsPadInUse` counts a stick change of more than a tenth. G3 is killed.

### Keyboard input on the shared pad hook: no regressions found
- **What moved:** KBM's `REX_HOOK_RAW(sub_82268C50)` is gone, and its key merge is now a filter on
  `eatlead_pad`'s chain. Autoplay's filter is added first (`first = true`), so KBM's device switch
  treats a script's pad as a pad, which is consistent.
- **The packet number:** it is now bumped by the chain per user. Before, KBM did it for user 0
  only, with the same rule.
- **Skips and flow aren't affected:**
  - The skip and the focus pause inject at `0x820AE72C` (`eatlead_pad_inject`, a mid hook in
    PollAllPads, **after** the wrapper returns). That's a different site from the wrapper hook, so
    there's no codegen conflict when this branch merges main.
  - The order stays wrapper (autoplay, then KBM, then glyphs) → pad_inject → the cutscene poll hook
    at `0x820AE730`.
  - So KBM still never sees the focus pause's synthetic START as pad use, and the cutscene skip
    still sees injected presses.
  - **Not built here,** because the branch predates skips and flow on main. Re-run the skips and
    flow headless suites after the merge with main, as a check.
- **The connection state** matches the old behaviour: the SDK's idle pad keeps user 0 connected.

### New finding, carried from the autoplay merge

**B8. Medium: shutdown can hang while an autoplay script waits.**
- This is `notes/review-autoplay.md` A1. This branch merged that code.
- `main.cpp`'s `OnShutdown` calls `kbm::Shutdown()` but not `autoplay::Stop()`. `Stop()` runs
  only on a title exit, which closing the window isn't.
- I reproduced the hang on 2c5de9a: over 5 minutes after SIGINT with a `wait_for` pending.
- **Fix:** add `eatlead::autoplay::Stop();` to `OnShutdown`, before `kbm::Shutdown()`.
- It only matters while autoplay is on, but it is the same file and the same one-liner as A1's fix.

### Verdict: PR #3 at 5598201 - **merge after B8** (or with autoplay's A1 fix brought in)

- B1 and B2 are closed with tests that catch their mutations, and the move onto the shared pad
  chain keeps every injection path in its old order.
- After the merge with main, run the skips and flow suites once.

## Re-review: PR #3, feature/kbm at 1156adc (2026-12-08)

**Scope:**
- `a5c03ff` and `1156adc`: the merges of feature/autoplay, which bring in A1 (B8), A2 and the swizzle fix
- `84e9528`: a debug log line for the camera gate

**B8: closed.**
- `OnShutdown` calls `autoplay::Stop()`, then `kbm::Shutdown()`, then `TitleApp::OnShutdown()`.
- That order is right: the script stops injecting input before KBM tears down.
- **Tested at runtime on this exact tip (1156adc):** the autoplay suite passes (S: SIGINT during a 600 s `wait_for` exits in 26 s; Q: exit 0).
  With `Stop()` removed from this `OnShutdown`, S is killed at 45 s (exit 137).
- See review-autoplay.md for the details and mutations.

**The merges:**
- The autoplay changes arrive unchanged.
- `OnTitleExit` keeps `autoplay::Stop()`, and the unit tests all pass.
- `glyph_sheet_test` needs the SDK's imgui folder, which a bare export doesn't have. That's expected.

**`84e9528` (debug log): fine.**
- It logs only when `debug_log` is on, and only on a change, with a 500 ms hold so quiet frames don't spam the log.
- It writes a function-local static from `BuildFrame` only, which is one thread.
- **Info:** the text "raw aim on/off" reports the camera gate, not whether raw aim actually applies. Raw aim also needs `RawAim()` and KBM
  being active. "gameplay camera running/stopped" alone would be exact.

### Verdict: PR #3 at 1156adc - **merge**
