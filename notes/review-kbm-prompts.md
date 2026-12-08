# Review: PR #10, feature/kbm-prompts at d3a8037 (2026-12-08)

**Scope:** the one commit on top of feature/kbm 1156adc:
- `eatlead_glyphs.cpp`: locating the sheet, the fetch-constant switch, building and uploading
- `eatlead_glyph_sheet.*`: the 512 sheet, `HiResFetch`, `IsGameSheetFetch`, `ClassifyHeader`
- the tests, `prompts_suite.sh` and `THIRD_PARTY.md`

**Method:**
- Read every changed line, and checked the fetch-constant fields against Xenia's `xe_gpu_texture_fetch_t`.
- Traced the game's physical-memory frees in the generated code (read-only).
- Built d3a8037 in my scratch clone (-j4).
- Ran the unit tests, 9 guard mutations, `prompts_suite.sh` (K R O), and three extra headless runs with KBM forced on from boot. Two of them
  used a scratch-only probe: every second, it compares our texture memory against what we last wrote.
- The build, generated code, probe and logs were deleted afterwards. No worktree touched, Dan's PC not touched.

## What I checked and found sound

### The header guard: exact match only, and it holds
- `ClassifyHeader` reports:
  - `kGame` only when the six words equal the game's captured words, and those are a valid 256x256 tiled 8:8:8:8 sheet fetch
  - `kOurs` only when they equal `HiResFetch(game, our base)`, and that isn't empty
  - anything else as `kOther`
- `Apply` returns on `kOther` before it writes. Even without that early return, it writes our words only over `kGame` and the game's words
  only over `kOurs`.
- The object is found by its exact inline name `ui_x360buttons`, through the game's asset table.
- **Mutations G1-G3** (no exact match, an empty "ours" accepted, no validity check on the game's words) are all killed.

### The fetch constant: right field for field
- The fields match Xenia's layout:
  - pitch: dword 0 bits 22-30
  - base: dword 1 bits 12-31
  - size: dword 2, 13 + 13 bits
  - `mip_max_level`: dword 4 bits 6-9
  - `packed_mips`: dword 5 bit 11
  - mip address: dword 5 bits 12-31
- The format, endian, swizzle, filters and clamps are kept.
- The 512 mip chain fits: 256/128/64/32 at +0/+0x40000/+0x50000/+0x54000, each level 4 KB-aligned, with no packed tail.
- Our base is in the 0xA0000000 view, which has no host offset, so `& 0x1FFFFFFF` is the physical address the GPU reads.
- **Mutations G6-G9** (packed_mips left on, max level kept, pitch kept, endian field cleared) are all killed.

### Freed or overwritten memory: no path found, and tested at runtime
- **Our texture is allocated once and never freed**, so a fetch constant holding our words can never point at freed memory.
- **The game's texture is never written.** Only the six words in the asset object change.
- **A stale header location:**
  - Every write is preceded by a fresh read and classification, so a moved, freed or reused object gives `kOther`, and the location is
    dropped without a write.
  - The one theoretical gap is freed memory that still holds exactly our 24 bytes, being switched back to the pad. Then the game's words
    are written into a dead block. That needs an exact 24-byte coincidence.
- **The reverse direction: could the game free *our* memory through words we planted?** This is what makes unloading an object that holds
  our words dangerous.
  - **Statically:** in the game's code, the only path to `MmFreePhysicalMemory` is `sub_82104DD8 → sub_820AE520`, which creates and frees a
    temporary 64x64 texture. The other callers are inside the D3D library. No per-asset texture is freed through its fetch constant.
  - **At runtime, the trigger is real:** with KBM forced on from boot, our words are written into the short-lived boot object (asset
    00A2), which the game then discards.
  - **In one run**, the game reused that object's memory while it still held our words. The guard logged "no longer holds the sheet" and
    wrote nothing.
  - **The probe found our texture intact every time:** 59 checks over a minute on the menu, then 86 checks through two level loads
    (`3e7adf58…` and `342be9db…`).
  - The asset-0111 object kept our words across both level loads, without moving.
- **Title exit:** a title launches once per process, and a title exit means an app shutdown. So the globals that are never reset (texture,
  header, original) have no relaunch path.

### Thread safety
- `Tick` (finding the sheet, switching and uploading) runs only on the game thread, from the input tick `sub_821116B0`.
- The build thread only touches host memory, and hands over under `g_build_mutex`.
- The layout-panel flags are atomics, and the op cache is under `g_op_mutex`.
- **The GPU side:** the 24-byte write isn't atomic, so if the game's draw thread copies the constant at that moment, it can read a mix.
  Every possible mix differs only in base, pitch, size, mip address and max level. All of those combinations still point inside guest
  physical memory with a valid format, so the worst case is one frame of a wrong sprite. No crash and no out-of-range read.
- The same applies to rewriting our texture in place after a rebind: one frame can mix the old and new sheets.

### Redraw on rebinding
- `CurrentKbmTexture` compares the built `GlyphSet` with the live one on every tick, and starts one build at a time.
- When the build lands, `Apply` uploads it. When the header already holds ours, it uploads without rewriting the words.
- **Suite run R** (A=G, forward=I) draws the rebound sheet, and its dump differs from the default one.

### The glyph art is original
- Keycaps, mice, arrows and the WASD cluster are drawn by code at run time.
- The fallback is a 5x7 pixel font written in the source.
- No image or font file is in the tree, and none is shipped. Labels use a system font on the player's machine.
- The game's sheet is read from memory at run time for the pad glyphs, and is never stored.
- `THIRD_PARTY.md` lists stb_truetype (MIT/Unlicense) and ImGui (MIT) through the SDK.

### Tests
- Unit tests: all pass, `glyph_sheet_test` with TrueType.
- `prompts_suite.sh`: 13/13 PASS.
  - K: found through the table, allocated once, drawn from the bindings, ours/game's/ours = 2+1 switches, never `kOther`, 512x512 dump.
  - R: rebound.
  - O: `prompt_icons=false` touches nothing.

## Findings

**P1. Low: a level load or reload isn't in the suite.**
- My two probe runs are the only evidence for the discarded-object and level-load paths. The suite stays on the front end.
- **Fix:** add a run that forces KBM from boot and walks into level 1 (the flow suite's `LEVEL` route), with a debug check like my probe
  (`debug_log`: re-read our texture once a second, log if it changed).
- Cheaper hardening for the boot case: switch only after the same header has been seen on two lookups in a row. The 00A2 object lives
  about one second.

**P2. Low: a partly changed header holding our words would never be restored.**
- If anything changed one of our six words in place, the result is `kOther`, and the location is dropped.
- The next lookup can't find it either, because it matches neither a game-sheet fetch nor ours. So the prompts would stay on our sheet
  after switching back to the pad.
- Nothing seen does this.
- **Fix, if wanted:** when an object named `ui_x360buttons` holds a fetch whose base is ours, put the game's words back.

**P3. Low: the detached build thread can outlive shutdown.**
- It writes `g_kbm_texture` and friends under `g_build_mutex` when it finishes. A build still running at exit, for example right after a
  rebind, can race static destruction.
- **Fix:** keep a `std::jthread`, or a shared flag the destructor waits on.

**P4. Low: two sheet-recognition checks survive mutation, and `Apply`'s order is subtle.**
- Removing the tiled-bit check (G4) or the non-zero-base check (G5) from `IsGameSheetFetch` leaves the unit tests green. Add one case each.
- `Apply` relies on `Upload()` running before `state == kGame` in its `&&` chain, so a rebind is uploaded while ours is already showing.
  That's correct, but fragile. A one-line comment, or splitting it in two, would protect it.

**P5. Info:**
- The 2x sharpness is only confirmed on the guest frontbuffer. Looking at the presented frame on an unlocked desktop (as the notes say) is
  still open.
- A torn fetch constant is benign (see "Thread safety").

## Verdict: PR #10 - **merge**
- The guard is exact-match only, and its key mutations are killed.
- The fetch fields are right, and the game's texture is never written.
- No path leaves the game pointing at freed memory: our texture is permanent, and the one real discard of an object holding our words left
  our memory untouched, on boot and through two level loads.
- The art is original, and the suite passes 13/13.
- P1 (put a level load in the suite) is the useful follow-up. P2-P4 are small.

# Review: fix/prompts-switch at 8c2ed6f (2026-12-08)

**Scope:**
- `DeviceSwitch::Settle`: input now records a time and settles. `BuildFrame` and `PromptsWantKbm` call `Settle(NowMs())` under
  `g_switch_mutex`.
- three logic tests
- a "key straight after a pad press" step in `prompts.txt`, with the suite's counts at 3 + 2

**Method:**
- Read the diff and every caller.
- Ran 6 mutations of `kbm_logic_test` on a scratch export.
- Built 8c2ed6f in my scratch clone (-j4) and ran `prompts_suite.sh` twice: **13/13 PASS both times.**
- Everything scratch was deleted afterwards.

## The checks
**No oscillation.**
- A switch goes only *toward the device used most recently* (`last_kbm > last_pad`, or the reverse, strictly), and only once the other
  has been quiet for 250 ms. A tie keeps the current state.
- With both devices in constant use, neither condition holds, so it stays put. To flip back, the other device has to become the most
  recent and then stay quiet itself for 250 ms.

**A held device keeps the prompts.**
- **Keyboard:** held keys call `NoteKbmInput()` on every frame (`BuildFrame`).
- **Pad:** a pad counts as in use on every poll while a button is down, a trigger is pulled or a stick is deflected past a quarter
  (`IsPadActive`).
- So the held device's timestamp keeps refreshing, and the other device can't win. The new `pad_held` test covers the pad side.
- (Older behaviour, unchanged: a pad with stick drift past a quarter would keep the pad for good.)

**No stuck state.**
- `Settle` runs every input tick (`BuildFrame`, menus included) and every glyph tick (`PromptsWantKbm`). So a held-back switch
  happens at most one frame after the 250 ms run out, even with no further input. That's the R flake the PR fixes.
- The timestamps start at `INT64_MIN/2`, so a device never used can't look recent.

**Thread safety.**
- `OnKbmInput` (UI listener and `BuildFrame`), `OnPadInput` (the pad filter on the polling thread), `Settle` and `IsKbm` all run under
  `g_switch_mutex`.
- `NowMs` is `steady_clock`, the same clock on every thread.

**The tests.**
- The new tests catch the key-after-pad and pad-after-key cases, and the held pad.
- **The suite** now checks 3 switches to ours and 2 back, including the step that failed before (R), and passes twice.

## Mutation log (scratch export, `kbm_logic_test`, all restored)

| # | Mutation | Result |
|-|-|-|
| S3 | `Settle` a no-op (the old behaviour) | KILLED |
| S4 | no hysteresis | KILLED |
| S5 | hysteresis 500 ms | KILLED |
| S1 | no "keyboard is the most recent" check on the switch to the keyboard | **survived** |
| S2 | no "pad is the most recent" check on the switch to the pad | **survived** |
| S6 | a tie switches to the keyboard (`>=`) | survived (a same-millisecond edge, harmless) |

**P6. Low/Medium (tests): the recency check isn't pinned.**
- Without it (S1), a pad player who simply stops touching the pad for 250 ms flips to keyboard prompts without pressing a key. S2 is the
  same the other way.
- The code is right, but nothing would catch a regression.
- **Fix:** a test where the pad is used, then nothing for 2 s, with `Settle` called every frame, and the prompts must stay on the pad. And
  the mirror for the keyboard.

### Verdict: fix/prompts-switch at 8c2ed6f - **merge**
- No oscillation, a held device keeps the prompts, nothing can get stuck, it's thread-safe, and the suite passes 13/13 twice.
- P6 is a small test addition and can follow.
