# Save slots, and the missing "New Game" (investigation only, 2026-12-10)

Report only: no code was changed. Evidence comes from the retail disc data, the recompiled code and the SDK source, plus
headless boots of the `main-verify` Release build (bd5eff2, Vulkan on lavapipe, `eatlead_resume.debug_log`). Dan's PC
was not used. The runs, scripts and screenshots are in the session scratchpad
(`/tmp/claude-1000/-srv-apps-matt-hazard/5190c8b9-6f7f-4cb1-bf7b-c91e98353cff/scratchpad/runs/`).

## TL;DR
- **"Only Continue, no New Game" is the original game's design, not a port bug.** The first main-menu row is a single
  widget (`New_or_Play` in the front-end map) whose label is `DG_MainMenu[0]` "New" on a fresh profile and
  `DG_MainMenu[1]` "Continue" once a profile exists. There is never a separate New row.
- **How to start a new game today:** Main menu → **Select Map** → "Hide and Sake" (chapter 1, the first entry) → A →
  "Are you sure you wish to overwrite the saved data?" **YES** → choose a difficulty. This loads the same intro map
  (`3e7adf58b645e78e`) that New loads. The Select Map screen itself says "WARNING: This option will overwrite your last
  SaveGame." The old save stays on disk until the new game reaches its first checkpoint, and then it is gone.
- **The game has one campaign save per gamer profile:** `Profile1/Save1.sav`. On a 360, people kept several playthroughs
  with several gamer profiles. The port emulates exactly one profile.
- **Multiple save slots are feasible port-side without touching the game:** a slot picker in the launcher, before the
  title starts, that points the emulated save storage at a per-slot folder. The existing save becomes slot 1 where it
  already is, with no files moved. **Estimate: about 4–5 days** for the recommended version (B below), or about 5–6 days
  with an SDK patch that keeps achievements shared (A below).

## 1. The missing New Game

### What the data says
- `Games/eng/0000000100000001.loc`, group `DG_MainMenu`: `[0] New`, `[1] Continue`, `[2] Options`, `[9] Select Map`,
  `[11] Credits` (plus debug and empty entries). Group `DG_PlaySP`: the 8 chapter names and `[8] WARNING: This option
  will overwrite your last SaveGame.`
- `Maps/CE314EA5F3F1F99E.map` (front end): the main-menu rows are `New_or_Play`, `Options`, `SelectMap`, `Credits`
  (and our `QuitGame`). Its script comment reads "Display options to load savegame or select map".
- `DG_Memcard[29]` "Are you sure you wish to overwrite the saved data?" is the prompt that Select Map shows.

### What the game does (headless, same build and data Dan has)
| Start state | First row | First A (storage check) | Next A on the first row | Select Map |
|-|-|-|-|-|
| Fresh user folder | **New** | op 13, op 14 (creates `Profile1` and `Save1.sav`) | `DG_Difficulty`, then a new game | greyed out |
| Profile and level 1 save (a `flow_suite G` seed) | **Continue** | op 13, op 3 | "load the saved data?" YES → the saved level. **NO → back to the menu, nothing else** | "Hide and Sake" → "overwrite the saved data?" → `DG_Difficulty` → the intro map, i.e. a new game |
| `Profile1` present, `Save1.sav` deleted | **Continue** | op 13, op 3 | "load the saved data?" (and loading fails, as in the damaged-save runs of savestate.md 3.1) | enabled |

- Dan's menu (Continue, Options, Select Map, Credits, Quit Game) matches the seeded run screen for screen.
- The label follows **the profile file, not the save file**. That matters for slots (section 3): a new slot must start
  from an empty folder, never from a copied `Profile1`.
- Port features ruled out: the label is chosen by the retail front-end script from the retail data. The fresh-profile
  run on the same build shows "New", so the quit-row map edit, the intro skip, save emulation and resume (off in
  these runs) don't hide it.
- An earlier note (qol-flow.md c, "Continue never takes focus") misread this. There is no separate Continue row to
  focus. The row reads New on a fresh profile, and it becomes Continue once a profile exists.

### Fix
None needed. Optional port polish, if wanted: put a "New Game" row on the menu that runs Select Map's chapter 1
path. It isn't worth it: it costs another front-end map edit (menu-quit.md shows how fiddly those are), and slots
solve the real wish better.

One thing for Dan now: the Select Map route **overwrites** his only save. To keep it, he can quit the game and copy
`%APPDATA%\EatLeadRecomp\user\` somewhere first, then copy it back later to return to it.

## 2. What the game itself supports
- Storage: the XContent package "Eat Lead" (content type 1) per gamer profile:
  `<user_root>/B13EBABEBABEBABE/445007EB/00000001/Eat Lead/Profile1/{Profile1, Save1.sav}` plus
  `.../445007EB/Headers/00000001/Eat Lead.header`. `Profile1` holds options, finished levels (the Select Map unlocks)
  and other `GS_Profile_*` groups (4100 bytes). `Save1.sav` is the checkpoint save, a fixed 316388 bytes, written
  with CREATE_ALWAYS by the save worker. The map id is at offset 8 (`342be9db1b25fc10` = level 1).
- The XUID `B13EBABEBABEBABE` is hard-coded in the SDK (`src/xam/user_profile.cpp:26`). There is one emulated profile.
- The engine can name more than one file: op 6 (`0x821761E8`) builds `Save%i` from a slot index, checked against the
  save descriptor's slot table (`sg+0x5C`). But the shipped scripts and UI only use slot 1: there are no slot strings
  and no slot UI. Driving more slots inside the game would mean new menus in the front-end map. **Not worth it.**
- Achievements are the SDK's own file, `<user_root>/achievements/445007EB.toml`. It is per user root, not per XUID.

## 3. Multiple save slots: design

### Shape (both variants)
- **The picker is in the launcher, before `app.LaunchTitle()`.** That is the same point where the launcher already
  sets `game_root` at the title layer, and the same ImGui `LatchedDialog` machinery as the update and wizard dialogs.
  `TitleState::ResolveRoots` reads `app.user_root` during `title.Load()`, so a value set there takes effect, and no
  save file is open yet. **There is no in-game switching at all.** "Switch save" in PC Settings sets the slot for the
  next start and offers a restart. The updater already has restart-with-the-same-arguments.
- Each slot row shows: a name (editable, default "Save 1", "Save 2"...), the last-played time (the `Save1.sav` mtime),
  and progress: the chapter name from the map id at offset 8. That needs an 8-entry table from map id to chapter,
  taken from the Select Map data. Only level 1 is known so far; finding the rest takes about half a day. Show "New
  game" for a slot with no save yet.
- Buttons: Continue (the selected slot), **New slot** (an empty folder, so the game shows "New"), Rename, Delete.
  Delete moves the slot to `user/deleted/<name>-<time>/` and never actually deletes it.
- When to show it: only when more than one slot exists, or when the player asks for it (a PC Settings toggle
  "Choose save at start", or holding Shift/BACK). So a single-slot player sees nothing new. The resume feature then
  works on the chosen slot: pick a slot, and if resume is on, it continues that slot.
- Slot metadata goes in `user/slots.toml` (names, last chosen slot), written atomically (temp file + rename). The game
  never reads that file.
- **Migration: none.** Slot 1 is the existing data exactly where it lives. No first-run copy or move, so no data is
  at risk.

### A. A per-slot emulated profile (SDK patch)
- Add an SDK setting for the profile XUID (default `B13EBABEBABEBABE`). Slot n uses its own XUID, so its package lives
  in its own `<user_root>/<XUID>/` folder.
- Good: the user root stays the same, so **achievements are shared**, logs, KBM bindings and other files are
  untouched, and it matches how a 360 kept several playthroughs.
- Cost: one more SDK patch (rebuild and re-pin both platforms; the SDK version check counts patches). Resume's
  `SaveOnDisk` walks every profile folder under the user root, so it must be limited to the active XUID. Otherwise it
  can see another slot's save and walk into a slot that has none (it then gives up harmlessly, but wrongly).
- About 5–6 days.

### B. A per-slot user root (port only) — recommended to start
- Slot 1 = `user\` (as today). Slot n = `user-slots\<n>\`, a sibling folder, not a child, so nothing scans into it. The
  launcher sets `app.user_root` at the title layer.
- Good: no SDK change; it is all in `port/launcher`.
- Cost: **achievements are per slot** (an unlock in slot 2 is not seen in slot 1, so toasts repeat). The SDK's
  title-specific profile settings are also per slot (Eat Lead writes none today). `resume::Init` takes the user root in
  `OnInit`, which runs before the launcher's `Main`, so resume must re-read it when the title starts. In dev mode
  (`--app.user_root` on the command line, as on Dan's PC harness) the command line wins: skip the picker there.
- About 4–5 days.

### Risks and how each is handled
| Risk | Handling |
|-|-|
| Corruption | The picker only reads save files. The game alone writes them, as today. Slot metadata is a separate, atomically written file. Delete is a move. Optional and cheap: keep `Save1.sav.bak1..3`, rotated at launch, as a net under the retail Select Map overwrite too (about 0.5 day). |
| Switching mid-game | Not offered. Switching = restart. |
| Two copies of the game on one slot | A per-slot lock file (like `ShaderCacheLock`). A locked slot shows as "in use" and can't be picked. |
| Auto-updater | Program files only; user data is in `%APPDATA%` and is untouched (installer.md). The update restart must reuse the slot already chosen (record it in `slots.toml` as "this session"), not ask again. The uninstaller's `--delete-game-files` deletes only the wizard's files; check that it leaves `user-slots\` alone. |
| Resume | It must follow the active slot: B re-reads the user root at title start; A filters on the XUID. Add a headless run with two slots that shows resume continues only the picked one. |
| A "new" slot made by copying a profile | Never do it: a lone `Profile1` shows Continue and then fails to load (section 1). New slots are empty folders. |
| Cloud/backups | Roaming `%APPDATA%` is not synced by OneDrive by default, and there is no Steam Cloud. Nothing to do. Problem reports should list slot names and sizes, not their contents. |
| Portable mode | The same logic relative to `<exe dir>\user\`. |

### Tests
- Unit tests (launcher test suite): reading slots (empty, missing save, damaged `slots.toml`), atomic metadata writes,
  delete as a move, the lock, dev-mode skip, the progress readout from a real seed save.
- Headless (resume_suite style): two seeded slots; picking each one loads that slot's level; a new slot shows "New";
  resume continues only the picked slot; slot 1 untouched byte for byte after playing slot 2.
- Mutation-test the guards: the dev-mode skip, the lock, the empty-folder rule for new slots, the resume re-point.
- One Windows pass when Dan's PC is free.

## Recommendation
1. Tell Dan the Select Map route (section 1), with the backup tip if he wants to keep his current run.
2. Build **B**: a launcher slot picker with per-slot user roots, about 4–5 days, plus the 0.5-day rotating `.bak`
   net. Move to A only if shared achievements matter enough for an SDK patch.
3. Leave the main menu alone.

## Implementation (feat/save-slots, 2026-12-10)

Design B, built. Where it differs from the plan above, and why:

- **The SDK freezes `app.user_root` once its modules start** (`kInitOnly`), so the launcher can't set it in `Main` as the
  plan assumed. The slot is set in `Configure` instead (before init): the one named by `EATLEAD_SAVE_SLOT`, else the last
  slot played (`slots.toml`), else slot 1. When the picker then picks a *different* slot, the launcher writes it as the last
  one, sets `EATLEAD_SAVE_SLOT` and restarts itself (the updater's restart, same arguments). Picking the slot already set
  carries on with no restart, which is the usual case: the picker opens on the slot played last.
- **"This session" is the environment variable**, not a field in `slots.toml`. The launcher sets `EATLEAD_SAVE_SLOT` for
  the slot it plays; restarts of the program while it runs (PC Settings' restart, an update or rollback from a copy that
  already settled its slot) inherit it and keep that slot without asking. A start from the desktop doesn't have it. The
  update offered at start-up comes before the picker, so its restart is like a desktop start: a player with several slots
  sees the picker then, for the first time that run. No state to go stale after a crash.
- **When the picker shows:** PC Settings → Game → *Switch save* (a one-shot, `save_slots.choose_on_next_start`, shown as a
  Restart row so the banner offers "Restart now", with the checkpoint warning in a level), or more than one slot exists, or
  the slot is in use by another copy. Not straight after a restart, unless *Switch save* asked for it. A player with one slot
  sees nothing new. The Shift/BACK hold from the plan was dropped: resume already uses both at start-up.
- **Delete** goes to the Recycle Bin on Windows (`SHFileOperation` with `FOF_ALLOWUNDO`; `FOF_WANTNUKEWARNING` makes Windows
  ask before deleting for good where it can't recycle). Elsewhere it is moved to `deleted-slots\`. Always behind a question
  with No selected. Slot n > 1 goes as a whole folder. Slot 1 can't go (it is `user\`): deleting it moves its `445007EB`
  folders, `achievements` and `save-backups` away and leaves `user\` and anything else in it (a portable install's shader
  cache) where it is, as an empty slot. A link or junction in place of a slot folder is never followed.
- **Locks** are `slot-locks\<n>.lock` in the config folder, outside every slot folder (so a slot folder can be recycled while
  its lock is held). A lock file that can't be made at all (read-only folder) doesn't count as "in use", so it can never keep
  a player from their save; only another copy holding it does.
- **Backups** are folder copies: `<slot>\save-backups\1..3\` each hold the slot's `<profile>\445007EB` tree (save, profile,
  header). At start-up, after the slot is settled and locked: no copy when backup 1 already equals the save (starting the
  game repeatedly must not rotate good backups away), and none when a `Save*.sav` isn't 316388 bytes (cut short by a crash).
  Staged in `save-backups\new` and renamed into place.
- **Progress:** the chapter comes from the map id at offset 8 of `Save1.sav`, against the game's own map table in
  `Games\0000000100000001.gam` at 0xD50: front end, then `342BE9DB1B25FC10`, `0DF708E29F347245`, `72D4559F7072D4DC`,
  `AB3C8AD81F82DF5B`, `22C8E206AC1BEDA3`, `92D9B0CFF2E94C1C`, `B52335D45509C50E`, `855873637D516443`, then the intro
  `3E7ADF58B645E78E` (which plays before level 1). Level 1 is confirmed by a real save; that the table is in chapter order
  is an inference from the order (eight levels for eight chapters), not yet seen in play. The picker shows "Chapter n of 8"
  (the port's own text, in five languages), not the game's chapter names, which would mean reading the game's `.loc` from
  the install (possibly a disc image) in the launcher.
- **Resume** takes the user root in `OnTitleLaunch`, not `OnInit`.
- **Portable mode:** slot 1 leaves `app.user_root` at the SDK default, exactly as before; other slots set it, and pin
  `app.cache_root` to slot 1's `user\cache` so the shader cache stays shared.
- **Controller in the picker:** the launcher's other screens take exclusive input, which makes the SDK hide the pads. The
  picker doesn't, and reads the pads itself (`TakePadPresses`, so a tap between two frames counts; held directions repeat).

Code: `port/launcher/core/save_slots.*` (folders, names, lock, delete, backups, start-up choice), `core/slot_picker.*` (the
picker's logic and pad mapping), `ui/slot_picker_dialog.*` (drawing, keyboard, mouse), `ui/launcher.cpp` (`Configure`,
`SettleSaveSlot`, `RunSlotPicker`). Tests: `port/launcher/tests/test_save_slots.cpp`, `test_slot_picker.cpp`, the
*Switch save* row and the strings in `port/tests/settings_menu_logic_test.cpp`, and `port/tests/headless/slots_suite.sh`.

Not checked yet: Windows (the Recycle Bin, and whether `FOF_WANTNUKEWARNING`'s "delete for good?" question really shows
with `FOF_NOCONFIRMATION`, and in front of a fullscreen game window: the delete runs on the UI thread, so the picker waits
for the answer, and nothing is deleted without one; `SetEnvironmentVariableW` across `CreateProcessW`, the picker with a real pad,
keyboard and mouse at the SDK's idle frame rate). Linux headless runs can't show the picker's drawing or its keyboard,
mouse and pad input at all.

## A copy from before the damage, and a notice (feat/save-damage-copy, 2026-12-11)

Finding 2 of review-save-slots.md, Dan's option (c): both. When `RotateSaveBackups` says `kDamaged`:

- **The copy.** `KeepCopyBeforeDamage` copies the newest backup that is itself a good save (1, else 2, else 3: backups
  made before the damage check may be garbage) to `<slot>\save-backups\before-damage\<yyyymmdd-hhmmss>\`, staged as
  `<name>.partial` and renamed. Nothing removes or replaces a kept copy; the rotation only knows `1`-`3` and `new`.
  When an identical copy is already kept (the save is still damaged, or wrongly judged so at every start), nothing new
  is made. A later, different good save that goes bad gets a folder of its own beside the first.
  - **Why no expiry** (Dan suggested "keep it until the player has a newer good save for N starts"): after a damaged
    save the player usually starts over, and the copy is then the only one of the old playthrough. Any expiry brings
    back the hole the finding is about, just later, and a player who returns weeks later loses it. A copy is about
    320 KB, and a new one needs a *different* good save to go bad, so they don't pile up: a save that stays damaged
    (including a false "damaged", review R1) makes exactly one.
  - No good backup at all (damaged on the first start after the update): nothing to keep, and no notice, since it
    would have nothing to offer.
- **The notice.** Whenever a kept copy hasn't been seen (`before-damage\notice-seen.txt` lists every copy dismissed;
  only folders named `yyyymmdd-hhmmss[-n]` count, so a folder the player makes there, a copy they remove, or a clock
  that went back never shows it wrongly or hides it; review-save-damage.md finding 3), the launcher shows "Your save looks damaged" after the slot is settled and before the title starts, so a
  one-slot player who never sees the picker gets it too: the copy's folder, how to put it back, **Open folder**
  (`OpenFolder`: Explorer, or xdg-open started in the background and not waited for; a folder only) and **OK**. OK (A, Enter, a click) dismisses it for that copy.
  Closing the window instead closes the program, like the picker's Quit, and the notice shows again next time. Presses
  in its first 0.6 s are ignored, so one meant for the picker can't dismiss it unseen. Five languages
  (`slots.damage_*`). Guard-worse-than-the-hole check: it is one press and never stops the game from starting; once
  dismissed, a save that stays damaged (or is wrongly judged damaged) starts with no notice.
- Tests: `slots_damage_*` in test_save_slots.cpp; headless `slots_suite.sh X` (four boots, `--save_slots.debug_notice`).
  Mutations of the protection (no copy, a copy replacing the kept one, the rotation clearing `before-damage`, an
  unchecked backup kept, the dismissal ignored, a copy at every damaged start, the notice on the oldest copy, a `.partial`
  counted) each fail the unit tests.

