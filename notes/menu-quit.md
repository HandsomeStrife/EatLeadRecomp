# Adding "Quit Game" to the menus: investigation and plan (2026-12-07)

> **Implemented on feature/quit: see section 7 (Implementation).** Sections 1 to 6 are the original
> investigation; where they disagree with section 7, section 7 is what shipped.

Static, read-only analysis of `recomp/image.bin` (capstone in `tools/.venv`), the generated code in
`port/generated/default`, the disc data in `game/disc`, and the ReXGlue SDK source in
`tools/rexglue-sdk`. Nothing was built or run, and nothing on Dan's PC was touched.
Addresses are guest virtual addresses. "Verified" means read in the disassembly or the SDK source.
"Inferred" means it fits the evidence but needs a runtime check.

## TL;DR

- **Menus are fully data-driven.** Dialogs (`gcUIDialog`), buttons (`gcUIButton`, template instances),
  and their behaviour (message handlers that run script actions `gcDo*`) are serialized objects. In-game
  dialogs (pause, options, yes/no) are in `Games/0000000100000001.gam`. The front end (main menu) is in
  `Maps/CE314EA5F3F1F99E.map`. Labels come from per-language string tables `Games/<lang>/0000000100000001.loc`.
  No C++ code builds menu items, so there is no "add item" function to hook.
- **The engine already has a "quit to dashboard" script op**: `gcDoConsoleOp` op 0. It writes the
  launch-data string `XLNI_DASH_ARCADE` and sets the exit flag. The retail data never uses it.
  We can run the same two writes from C++ at any time. This is the game's own shutdown path:
  every frame loop stops, GameMain runs its teardown, and `main` calls `XamLoaderLaunchTitle(NULL)`.
- **On ReXGlue that path ends the title**, and then `TitleApp::OnTitleExit` shows a host prompt:
  "Title exited: Restart / Exit". We override `OnTitleExit` in `EatleadApp` to close the app when *we*
  asked for the quit. **Caveat:** console op 1 (storage removed, then "Return to Title Screen") uses the same
  exit path to **relaunch** the game. It must keep restarting, not quit.
- **Fallback that already works:** closing the window, and Alt+F4 on Windows (SDL3 default), call
  `RequestShutdown(0)`. That unloads the title and stops the guest threads. It's not graceful
  (on Linux the guest main thread ignores the stop for the 2 s timeout, then logs a GPU packet error),
  but the process exits. This path was not tested on Windows.
- **ReXGlue has no overlay/union VFS.** It has only `game:`/`d:` (one host dir or disc image), an optional
  separate `update:` mount, and a null HDD. Serving patched menu data would need a path-redirect hook
  plus a relocating editor for the binary object format. **Not recommended** (see Option B).
- **Recommendation:** ship the exit plumbing first (half a day). Then add the menu item by **runtime injection**
  (Option A): clone the last button of the main menu and the pause menu when the dialog instance is built,
  label it from our own 5-language table, and confirm through the game's stock `DG_YesNo` dialog.
  A short **logging pass on Dan's PC** comes first, because the widget/instance layout can't be pinned
  down statically. If injection proves impractical, the interim is a host prompt (ReXGlue's
  `ShowPrompt`) opened by Esc / window close, which then calls the same `QuitGame()`.

## 1. How Vicious Engine builds menus

**Class/registry.** Every engine class registers through `0x8209A6D8(name, displayName, typeId, parent, factory, ...)`.
There are 634 call sites. The script/UI vocabulary includes `gcUIDialog` (id 0x81), `gcUIDialogInstance`,
`gcUIButton` (0x205), `gcUIButtonInstance`, `gcUIListBox` (0x86), `gcUITemplate*`, `gcUIGroup`,
`gcUIStateMachine`, `gcMessageHandler` (0x116), `gcStringTable` (0x11C), `gcStringTableValue` (0x17B),
`gcUITextString` (0x17A), and actions `gcDoUIShowDialog` (0x8A), `gcDoUIHideDialog`, `gcDoUISetText`,
`gcDoUISendMessage`, `gcDoConsoleOp` (0x1DF), `gcDoSystemUI`, `gcDoLoadMap` (0xB2), `gcDoSwitch`,
`gcDoEvaluation`, and values `gcValControllerState`, `gcValUIVar`, `gcValGameSetting`, `gcValConsoleInfo`.

| class | factory | vtable | notes |
|-|-|-|-|
| gcDoConsoleOp | 0x821AB670 | 0x8200ADD0 | Execute (slot 13, +0x34) = **0x821974D8**; op enum at +0x0C |
| gcDoUIShowDialog | 0x82214960 (ctor 0x821F2A98) | 0x820137A0 | Execute = **0x82259630**; dialog ref at +0x4C, param values at +0x90; gets/creates the instance via 0x82259590 |
| gcMessageHandler | 0x82199898 | 0x8200A9C4 | slot 13 = 0x8221E358 |
| gcUIButtonInstance | 0x8221F880 | 0x82011490 | |
| gcUIDialogInstance | 0x82240990 | 0x82017528 | |
| gcUIDialog | 0x822408B8 | 0x82017BA8 | |
| gcDoUISetText | 0x821F23E0 | 0x8200EFB0 | Execute = 0x8224C438 |
| gcStringTableValue | 0x82209118 | 0x82011150 | |
| gcDoSystemUI | 0x821B3388 | 0x8200BC08 | |

Action objects share one vtable layout: slot 13 (+0x34) is Execute/Evaluate, and slot 24 (+0x60) is the
editor "describe" (e.g. 0x82182CD8 prints `Console.%s(`, and 0x821F3258 prints `%s.Show(` / `HideDialogOld`).

**Data format.** It is a block-structured binary graph. `BBBBBBBB <absolute end offset> <count>` opens a block,
`BEBEBEBE` closes one, a record starts with its u32 type id, names are a fixed `00000024` + 0x24-byte
field, and object references are `07000000 00020000 <typeId> <64-bit GUID>`.
Every block carries **absolute file offsets**, so inserting anything means relocating the rest of the file.

**Where the menus are:**
- Main menu: `DG_MainMenu` at 0x48E414 in `Maps/CE314EA5F3F1F99E.map` (the front-end map; it is the only file
  that contains the name). Its block runs to 0x647F40. Nearby objects: `DG_MainMenu_Debug` (opened by a
  `gcDoEvaluation` on `gcValControllerState`, so a debug pad combo), `Group_Main`, `Main`, `Select`,
  `SelectMap_Index`, `PlaySP_LoadMap`, `DG_Difficulty`, `DG_Splash` ("Press START"), `DG_CreditsReal`.
- Pause menu: `DG_Pause` at 0x9B1ADC in `Games/0000000100000001.gam` (plus `DG_Pause_Proxy` 0x9B18FC;
  0x999E40 is a variable named DG_Pause in the HUD script). It also opens `DG_Options_Debug` on a pad combo.
- Stock confirm dialog: **`DG_YesNo`** at 0xA8F9AC in the `.gam`, with `UI_Var_YesNo`, `Param1`, relations
  `DG_Parent`/`DG_Previous`/`DG_Next`, `Group_YesNo` with buttons `Yes`/`No` (template `TP_SelectionSmall`),
  and message `Select`. Inferred usage: the caller sets `Param1` (prompt text) and `DG_Parent`, shows it,
  and gets `UI_Var_YesNo` back via a message to the parent.
- How a button is declared and how its action is dispatched (inferred): a template-instance button inside the
  dialog's `Group_Main`, plus a `gcMessageHandler` for the `Select` message that runs a list of
  `gcDo*` actions (`gcDoUIShowDialog`, `gcDoLoadMap`, `gcDoConsoleOp` ...). The action VM calls each
  action's vtable+0x34.

**Console ops used by the shipped data** (op at record+0x34, counted over the .gam and all maps):
1 (x2, in `DG_MemCardWait` near "Return to Title Screen"), 14, 15, 24, 25, 26, 27. **Op 0 is never used.**

## 2. Strings (5 languages)

`.loc` layout: named groups (`DG_Pause`, `DG_MainMenu`, `UI_Misc`, `DG_Memcard`, ...). Each entry is
`00000087 BBBBBBBB <end> 00000005 <len> <UTF-16BE text, NUL> <u16 key hash> <u16 index>`.
**The key hash is the same in every language**, so it is a stable id. A dumper is in my scratch notes and
easy to recreate (`loc.py`: find `00000087 BBBBBBBB`, read len at +16).

Existing strings worth reusing (hash in brackets):

| | eng | fre | ger | ita | spa |
|-|-|-|-|-|-|
| DG_Pause[3] Quit (1925) | Quit | Quitter | Verlassen | Esci | Salir |
| DG_Pause[5] confirm (7b5f) | Are you sure you wish to quit?  All unsaved data will be lost. | Voulez-vous vraiment quitter{nbsp}? Toute donnée non sauvegardée sera perdue. | Wirklich verlassen? Alle ungespeicherten Daten gehen verloren. | Uscire dal gioco? Tutti i dati non salvati andranno perduti. | ¿Seguro que deseas abandonar?  Se perderán los datos no guardados. |
| DG_Memcard[27]/[28] (66bb/44d9) | Yes / No | Oui / Non | Ja / Nein | Sì / No | Sí / No |
| DG_MainMenu[11] Credits (0375) | Credits | Crédits | Mitwirkende | Riconoscimenti | Créditos |

The pause menu already has **"Quit"**. Going by its confirm text it most likely quits to the title/main menu,
not to the OS (verify in the logging pass). So the new item needs a distinct label.
New strings (ours, kept in the port, not in the disc files):

| key | eng | fre | ger | ita | spa |
|-|-|-|-|-|-|
| item label | Quit Game | Quitter le jeu | Spiel beenden | Esci dal gioco | Salir del juego |
| confirm (main menu) | Are you sure you want to quit the game? | Voulez-vous vraiment quitter le jeu{nbsp}? | Spiel wirklich beenden? | Vuoi davvero uscire dal gioco? | ¿Seguro que deseas salir del juego? |
| confirm (pause) | Quit the game?  All unsaved data will be lost. | Quitter le jeu{nbsp}? Toute donnée non sauvegardée sera perdue. | Spiel beenden? Alle ungespeicherten Daten gehen verloren. | Uscire dal gioco? Tutti i dati non salvati andranno perduti. | ¿Salir del juego?  Se perderán los datos no guardados. |

(The Italian pause confirm can simply reuse DG_Pause[5], which already says "exit the game". `{nbsp}` is the engine's
own markup, used in the French table. Use it rather than a raw U+00A0.)

Language selection: the `.loc` path is built at 0x82095DC0 as `"%s/%s/%s/%s.loc"` with the language folder from
`0x820914D0([0x8243E460], ...)` (eng/fre/ger/ita/spa). The port should pick its strings from the same folder
(capture it in a hook there) rather than from a separate host setting, so the label always matches the game.

## 3. The game's own exit path (verified statically)

```
flags   0x8243E449  "leave level"   set 0x82090E40(b) / get 0x82090E60
        0x8243E44A  copy of it      0x82090E50 / 0x82090E70
        0x8243E480  EXIT GAME       RequestExit 0x82093630: stb 1 -> [0x8243E480]
KeepRunning 0x8209B248: pumps system callback [0x8243E484], then
            returns !([0x8243E480] || [0x8243E449]). 17 loops poll it
            (gameplay 0x8225F908, level 0x8225FFA8.., FMV 0x8225DBA4, loading 0x8225F6F4 ...)
GameMain 0x822601D8: launchData[0x824F9378] = "" ; init ; OuterLoop 0x82260110 ;
            teardown 0x82267A68, 0x820938F8, 0x82121350, 0x820E3B98, 0x8216A1C0 ; return 1
OuterLoop 0x82260110: do { clear 449; RunLevel } while (449 was set)  -> 449 = change map,
            480 alone = fall out and return
main 0x82267F90: GameMain(); 0x82269860(launchData, 0); sleep forever (0x82269FD8)
0x82269860: if launchData == "XLNI_DET_MEDIA"   -> XamLoaderLaunchTitle(NULL, flags|2)
            if launchData == "XLNI_DASH_ARCADE" -> XamLoaderLaunchTitle(NULL, flags|0x100)
            else                                 -> XamLoaderLaunchTitle(launchData, flags)  ("" = relaunch self)
```

`gcDoConsoleOp::Execute` 0x821974D8 switches on op (+0x0C):
- **op 0** (0x82197704): `strcpy(0x824F9378, "XLNI_DASH_ARCADE")` (0x82092E50), then `RequestExit()`. This is **quit to dashboard**.
- ops 0x14-0x1E, 0x24: XUser/XContent/Live calls.
- everything else goes to `0x82182EC8`, a byte jump table at 0x82008938 over ops 0..31: **1, 31 -> RequestExit with the launch
  data left "" (relaunch self)**, 18 -> set "leave level" (0x82090E40(1)), 27 -> 0x820B12B0, and so on.

**On ReXGlue:** `XamLoaderLaunchTitle_entry` (`src/xam/xam_info.cpp:280`) records the launch path (NULL logs
"The title exits to the dashboard", "" records `game:\default.xex`) and calls `TerminateTitle()`. That runs the
title-terminate notifications, stops the other guest threads, and exits the calling (main) thread.
The "Title Monitor" (`title_state.cpp:711`) then sees the main thread end and reports
`TitleExitReason::kNormalExit`, which posts `TitleApp::OnTitleExit` (`src/app/title_app.cpp:180`).
The default is a prompt, "Title exited / The title has exited. [Restart] [Exit]". **Nothing in the SDK acts on
`launch_path`**, so today a relaunch (op 1) also ends at that prompt.

## 4. Fallback: window close / Alt+F4 (checked in the SDK source, not tested on Windows)

- SDL3 `SDL_EVENT_WINDOW_CLOSE_REQUESTED` / `SDL_EVENT_QUIT` -> `UIEvent::kClose` -> close handler set in
  `app.cpp:360` -> `rex::app::RequestShutdown(0)` -> `TitleApp::OnStop` -> `runtime.Unload()` -> `TerminateTitle()`
  -> `StopGuestThreads(terminate_timeout_ms)`.
- Alt+F4: SDL3 `SDL_HINT_WINDOWS_CLOSE_ON_ALT_F4` defaults to true (`SDL_windowsevents.c:407`), and the SDK never
  overrides it, so Alt+F4 is a close request.
- How clean it is: the local Linux runs that ended by SIGINT (the same `RequestShutdown(0)` path), `port/run/logs/eatlead_005/006.log`,
  show `Guest thread 'Main XThread' entry 82269C10 still running after 2000 ms`, then
  `gpu: indirect buffer failed to execute a packet`, then normal Vulkan teardown. So it exits after about a 2 s stall,
  without the game's own teardown. Run 004 crashed, but that was the known "X killed first" case in `codegen.md`.
- So **players can already exit with the window's X or Alt+F4** (worth telling Dan now). It is abrupt but
  harmless for saves, because the game only writes saves at autosave points.

## 5. Options for the menu item

### Option A (recommended): runtime injection via hooks, no data changes
Add one extra button to `DG_MainMenu` and `DG_Pause` instances at runtime, cloned from their last button.

Pieces:
1. **`QuitGame()`** (any thread, pure guest-memory writes; this is exactly console op 0):
   write `"XLNI_DASH_ARCADE\0"` to 0x824F9378, set `g_quit_requested = true`, and store byte 1 to 0x8243E480.
   Use the same `GuestPtr`/byte-swap helpers as `eatlead_hooks.cpp`.
2. **Exit intent**: `REX_HOOK_RAW(sub_82269860)` reads the launch-data string at r3 before calling through.
   `"XLNI_DASH_ARCADE"` (or `g_quit_requested`) means kQuit; `""` means kRelaunch.
3. **`EatleadApp::OnTitleExit` override** (`main.cpp`): kQuit -> `rex::app::RequestShutdown(0)`;
   kRelaunch -> `RestartTitle()` (protected in TitleApp, so this fixes op 1 too); unknown -> `TitleApp::OnTitleExit(reason)`
   (stock prompt). Unknown keeps today's behaviour, so if the intent hook misfires the prompt still appears.
4. **Inject the button**: hook where `gcDoUIShowDialog::Execute` (0x82259630) obtains or creates the dialog instance
   (`0x82259590`). After the stock call, if the dialog is `DG_MainMenu` or `DG_Pause`, clone the last button of
   `Group_Main` (Credits / Quit), append it, offset it by one row, fix up the up/down focus links, and set its text to our
   label. Mark the clone (keep its pointer) so it can be recognised later.
5. **Select**: hook the button's select handling (the `gcUIButtonInstance` vtable 0x82011490, or the `gcMessageHandler`
   Execute for `Select`). When it fires for our clone, swallow it and show `DG_YesNo` with our confirm text as
   `Param1` and the menu as `DG_Parent`. When the Yes result for our request comes back, call `QuitGame()`.
   If driving `DG_YesNo` from C++ turns out awkward, call `QuitGame()` behind ReXGlue's `GetUI().ShowPrompt({...,
   .buttons={Yes, No}})` instead. That is still a confirmation, just drawn by the host.

Unknowns that need the logging pass (step 2 of the plan): the dialog-instance child list layout, how a button's
row/position and focus neighbours are stored, the button-to-handler link, and whether the pause "Quit" goes to the main menu.

### Option B: patched data via a VFS redirect (not recommended)
- ReXGlue's `FileSystem::ConfigureStandardMounts` (`src/filesystem/file_system.cpp:332`) mounts one game root (host dir or
  disc image) and an optional `update:` dir. There is no overlay or union. We would need a hook on the game's file-open
  wrapper (or an SDK change) to redirect `Maps\CE314EA5F3F1F99E.map`, `Games\0000000100000001.gam` and the 5 `.loc`
  files to patched copies under `user_root`.
- The real cost is authoring: a new button, a `Select` handler, a `gcDoConsoleOp` op 0 and a `DG_YesNo` call need new
  GUID-referenced records, and every later `BBBBBBBB` end offset in a 38 MB / 68 MB file has to be relocated, as do the `.loc` files.
  None of the schema is documented, and mistakes fail silently at load. Days of format reverse-engineering, high risk, and it
  would need a per-disc-revision patcher, since we may not ship patched data. The one attraction is that the engine would
  then run op 0 itself.

### Option C (interim, about an hour on top of step 1): host quit prompt
Bind Esc (keyboard) to a ReXGlue `ShowPrompt` "Quit Eat Lead? Yes/No", and optionally ask the same on window close,
then call `QuitGame()` so the game's own teardown runs. It needs no game reverse-engineering, but it isn't in the game's menus.
Check that ImGui prompts are pad-navigable before relying on it with a controller.

## 6. Implementation plan

1. **Exit plumbing** (`port/src/eatlead_hooks.cpp`, `main.cpp`; about half a day, after matt-hazard-fps finishes in `port/src`):
   `QuitGame()`, the `sub_82269860` intent hook, and the `OnTitleExit` override. Test by temporarily calling `QuitGame()` from a
   debug hotkey or setting. Expect "The title exits to the dashboard" in the log, the teardown functions returning, and the process exiting
   with code 0 and no 2 s "still running" warning. Also check that the storage-removed path relaunches.
   Mutation check per CLAUDE.md: break the intent check and confirm a quit falls back to the prompt rather than a restart.
2. **Logging pass on Dan's PC** (build only, Dan drives the menus): log-only hooks on `0x82259630` (dialog shown: resolve the
   name), `0x821974D8` (console op number), the `gcMessageHandler` Execute 0x8221E358 (which handler fires on Select), and
   `gcUIButtonInstance` vtable slots (0x82011490). Press each main-menu and pause-menu item, then Yes and No in `DG_YesNo`.
   That gives the child-list layout and the select path for step 3.
3. **Inject "Quit Game"** into `DG_MainMenu` and `DG_Pause` (Option A, steps 4-5), with the strings from section 2 picked by the
   language folder from 0x82095DC0. Re-review after it works (CLAUDE.md), especially focus wrap-around, B/back, and the pause menu
   during autosave.
4. If step 3 stalls, ship Option C and keep step 3 as a follow-up.

Files: `port/src/eatlead_hooks.cpp` (hooks, QuitGame, strings), `port/src/main.cpp` (OnTitleExit override), and
optionally `port/src/eatlead_settings.h` (an `eatlead.quit_confirm` toggle). No disc files change.

## 7. Implementation (feature/quit, 2026-12-07/08)

What shipped differs from the plan above in one important way: the menu items are **data**, served as patched
copies of the game files at run time, and code only recognises the answer. Section 5's Option B turned out to be
workable once the file format was understood; Option A (building widgets in code) was not needed.

### What the player sees
- **Main menu:** a fifth row, **Quit Game**, below Credits. Navigation wraps (Up from New lands on it). The frame
  behind the rows is stretched so the row sits inside it, and the "A Select" footer moves down with it.
- **Pause menu:** the game's own **Quit** (to the main menu) is unchanged; a new **Quit to Desktop** row sits
  below it (Options, Restart, Quit, Quit to Desktop; wraps).
- Both open the stock **DG_YesNo** box with one question: "Are you sure you want to quit to the desktop?  All
  unsaved data will be lost." (5 languages). YES quits; NO or B closes the box. Both open on NO (the main menu
  one since fix/quit-box-cancel, see "B and the focus on DG_YesNo" below; before it, it opened on YES and B did
  nothing).
- YES runs what script op 0 does: launch data `XLNI_DASH_ARCADE` + RequestExit (0x82093630). The game tears down
  normally, `main` asks for the dashboard, ReXGlue ends the title, and `EatleadApp::OnTitleExit` closes the app
  (exit code 0, about 0.1 s after YES on Linux). Any other title exit (console op 1 relaunch, a crash, unknown)
  keeps the stock "Title exited: Restart / Exit" prompt.

### Files
- `port/src/eatlead_quit_data.{h,cpp}`: builds the patched data. Reads the retail files through the title's file
  system (folder or disc image), checks every byte it touches against the retail bytes, and writes copies under
  `<cache_root>/eatlead_patch/eatlead-quit-7/` (stamp file; rebuilt when the version or source sizes change). On any
  mismatch nothing is served and the menus stay retail (logged: "menu items disabled, ..."). Never writes the disc.
- `port/src/eatlead_quit.{h,cpp}`: mounts that folder as `\Device\EatleadPatch` (`patch:`), redirects the CRT
  `CreateFileA` (0x82268A50) for the 7 patched files, recognises our objects while they load, and turns YES into
  the quit. Settings (scope `eatlead_quit`): `menu_items` (default true), `debug_quit_after_s`,
  `debug_relaunch_after_s` (test triggers, counted from the front end map opening).
- `port/src/eatlead_dialog_ops.{h,cpp}`: the one hook on the show / hide dialog ops, with listeners (quit, glyphs).
- `port/src/main.cpp`: `OnTitleLaunch` (build + mount) and `OnTitleExit` (close only for our quit).

### The data format (what the patch relies on)
- Files are a stream of blocks `BBBBBBBB <absolute end> <version> ... BEBEBEBE` (at `end`). Inserting or removing
  bytes means moving every block end at or past the edit (`Insert`/`Erase` scan for valid blocks; verified to find
  exactly the tree's blocks in the map and the .gam, no false positives). Block terminators sit on 4-byte boundaries;
  variable-length records pad before their terminator.
- Object references are `<type> <guid> <size> <inline flag>`; string references are `0x11C <table guid> <size> 0
  <hash> <index>`. A string table's header size field must grow with the table (else every string shows "???"), and
  new entries go **before** the table's trailing flag byte.
- Menu items are `gcUITemplateWidget`s. After the base fields: 4 navigation handles (left, right, up, down), 2 layout
  anchors, 2 u16, u8 5, then position (x, depth, vertical), rotation, scale (x, depth, vertical), pivot, opacity.
  Rows stack by their anchors; the position fields do not move them.
- Handles are `salt << 16 | slot`; slots index a per-dialog table whose size is a count stored before the dialog's
  root widget. A dialog record also stores its instance size (template +0x58): a dialog that gains a row needs more,
  or opening any sub-dialog from it corrupts memory (found the hard way in the pause menu).

### Edits
| File | Edit |
|-|-|
| `Games/<lang>/0000000100000001.loc` (x5) | `DG_MainMenu` += [12] label, [13] question; `DG_Pause` += [7] label. Extra NULs keep each entry a multiple of 8 bytes. |
| `Games/0000000100000001.gam` | DG_YesNo's default text -> DG_MainMenu[13] (every retail caller sets its own text, so only ours shows it). New pause row cloned from Restart: renamed QuitToDesktop, handle slot 12, label DG_Pause[7], its OnShow text -> the question, its YES fade actions emptied (no restart). Quit.down and Options.up -> new row. Slot count 12 -> 13, instance size +0x1000. |
| `Maps/CE314EA5F3F1F99E.map` (front end) | New row cloned from Options: QuitGame, Btn_Debug's handle slot (Btn_Debug, a hidden debug-only widget, removed), label DG_MainMenu[12], ShowDialog retargeted DG_Options -> DG_YesNo, depth -1. Select Map depth -3, Credits -2 (see the fix below). Credits.down and New.up -> new row. Frame vertical scale 1.1 -> 1.7; footer bar down 72. Instance size +0x1000. |

The runtime recognises three objects by their stream position while the data loads (`sub_82099640`, the object
factory; the reader stream is one shared object, so `sub_82098860` records which file it is reading): our two
`ShowDialog`s and DG_YesNo's YES/NO `HideDialog`s. A dialog-op listener (`eatlead_dialog_ops`, on 0x82259630 /
0x82259258) remembers whether the last dialog shown was ours, and on YES quits only then.

### Dead ends worth knowing
- Copying a ShowDialog **with nested handlers** into a *new front end widget* crashed on front end unload (quit and
  New Game alike); DG_YesNo shown **without** the caller's handlers crashes in game. Hence: main menu = retargeted
  Options (no handlers), answer read in code; pause = cloned Restart (with handlers), answer read in code.
- Removing the pause dialog's own hidden `Debug` widget breaks its load, so the pause row gets a new slot instead.
- Retail RequestExit is fine on ReXGlue; an attempt to soften it (end only the level loops) was removed.

### Verification (Linux, worktree build)
- Byte check: the C++ generator's 7 files are byte-identical to an independent Python implementation of the
  same edits (`final2.py` in the session scratchpad).
- End to end, null GPU with `eatlead_debug.pad_script` (new game path from port/tests): main menu YES -> exit 0
  via the dashboard; main menu NO and B -> keeps running, "answered NO" logged; pause YES (Left, A) -> exit 0;
  pause NO -> keeps running; pause native Quit (YES) -> back to the main menu (front end loads again), no quit.
- Exit path (patch off): debug quit -> dashboard route, the app closes itself, exit 0; debug relaunch (op 1)
  -> launch data '', stock prompt shown (screenshot), the app stays open.
- Mutation tests: (1) `OnTitleExit` guard removed -> the relaunch check fails (the app closes); (2) any DG_YesNo YES
  quits -> the native pause Quit scenario fails (the game quits instead of returning to the menu). Both restored.
- Screenshots (lavapipe): the main menu with five rows inside the stretched frame.

### Windows pass (2026-12-08 02:34, PC, d3d12, under pc.lock)
- Main menu -> Quit Game -> YES: confirmation shown with the new text, exit code 0 after 32 s, log shows the
  dashboard route and "close the app". Pause -> Quit to Desktop -> Left -> YES: exit code 0 after 58 s.
- Screenshots (session scratchpad `winshots/`): five main menu rows inside the frame with the footer below; the
  pause menu with Options, Restart, Quit, Quit to Desktop (highlighted, readable); both confirmation boxes.

### Open points
- ~~The pause confirmation defaults to NO and the main menu one to YES~~ Fixed, see "B and the focus on DG_YesNo".

### Fixed: Quit Game unreadable when highlighted (2026-12-08, eatlead-quit-7)
- **Symptom (Windows, D3D12):** with Quit Game focused its text turned dark as designed but the bright focus plate
  did not show: dark text on a dark plate. Unfocused, the row showed the frame's metal instead of its own plate.
- **Cause, confirmed:** depth (draw order), not the frame stretch as such. The menu rows are layered by depth
  (negative = in front): retail New -6, Options -4, Select Map -2, Credits -1, the frame sprite 0, the footers +1.
  The clone sat at -0.5, half a unit in front of the frame; a row's plates draw just behind its text, so they lost
  to the frame (which, stretched, now lies behind the fifth row). Evidence, by serving edited copies of the map
  under the same stamp and rendering on Linux (lavapipe): at -0.5 the unfocused plate is frame metal and the focus
  plate only just wins (Linux showed it, D3D12 did not); with every gap at least 1 the row shows its own dark plate.
- **Fix:** Select Map -2 -> -3, Credits -1 -> -2, Quit Game -1 (every gap >= 1, as in retail).
- **Verified:** C++ output byte-identical to the Python reference (7 files); Linux: unfocused row shows its own plate;
  Windows D3D12 (autoplay harness screenshots, from the game's own frame): Quit Game unfocused dark plate, focused
  bright plate with dark text, like New; confirmation shown, NO answered, exit 0.

### Rebase onto main (2026-12-08)
- Built against the pinned SDK without rebuilding it: Linux `-DEATLEAD_REXGLUE_PREFIX=/srv/apps/matt-hazard-wt/sdk-shared/install`
  (0.13.1.1-dev.g65a50da1), Windows `D:/matt-hazard/wt-sdk-depthbias/out/install/win-amd64`.
- Main's keyboard and mouse glyphs hook the same two dialog ops (to notice the Controller Layout screen), a duplicate
  symbol at link. `port/src/eatlead_dialog_ops.{h,cpp}` now owns both hooks and calls listeners before the op runs
  (like `eatlead_pad`'s filter chain); quit and glyphs each add one listener in `OnTitleLaunch`.
- Rechecked after the rebase: the Quit suite (6 runs, all pass), the Controller Layout still seen by glyphs
  (headless: pause > Options > Controller Layout, show and hide logged), port unit tests all pass
  (`EATLEAD_IMGUI_DIR` pointed at the installed SDK's include folder, as the worktree has no submodule checkout),
  the "any YES quits" mutation again fails the native pause Quit check, and the Windows autoplay check above.

### Review follow-up (notes/review-quit.md, 2026-12-08)
- **Q1:** `port/tests/headless/quit_suite.sh` covers the debug quit (exit 0), the debug relaunch (stock prompt, still
  running), main menu YES / NO / B, pause Quit to Desktop YES / NO, the pause menu's own Quit (back to the main menu),
  the Controller Layout show through the glyphs' listener, the 7 served files against `quit_outputs.sha256` (stored
  hashes, no game data; they equal the Python reference's output), and the reuse of written files. All pass.
  Mutations: the `OnTitleExit` guard reduced to "normal exit" fails E (4 checks); "any YES quits" fails U (2 checks).
- **Q2:** rebased onto main with PR #10: `eatlead_dialog_ops` is the only definer of the two hooks; the glyphs and quit
  are listeners. The Controller Layout route (C) and `prompts_suite.sh` pass.
- **Q3:** `QuitGame` saves the hook's registers around RequestExit and puts them back.
- **Q4:** the stamp now holds a fingerprint of each source (size and an FNV-1a hash of 16 blocks of 64 KB, about 7 MB
  read instead of 107 MB), plus the outputs' sizes and the two watched object positions. A matching stamp with the
  outputs present skips reading and patching (log: "patched menu data already written"); anything else rebuilds.

### B and the focus on DG_YesNo (fix/quit-box-cancel, 2026-12-10)
Found in review (notes/review-kbm-back-skip.md Q1): on the main menu's Quit Game box, B (and Esc once it is B in the
front end, PR #35) did nothing, and the box opened on YES, so Esc then Return quit the game.

What was found (headless probes, static reading of the .gam):
- **DG_YesNo has no back at all.** B did nothing on every DG_YesNo, the pause menu's own Quit and Restart included
  (they open on NO, so there it was never a trap). Message 0x14 is *select* (the Yes and No buttons hide the box on
  it); the dialog's own 0x14 handler (the `menu_cancel` evaluation at 0xA8FA48) never runs on B.
- **Focus.** The pause rows' ShowDialog carries handlers: one sets the text and runs
  `gcDoSetValue(gcValUIFocus(DG_YesNo, No = 0x5C150005), 1.0)`, which opens the box on NO. Running that op from code
  on the main menu box did not work (it focused something, but A still answered YES): it needs the handler's context.
- **HideDialog(0) from code does not close the box.** Its target is `<Initiator>`-relative; run from KeepRunning it
  sends the NO answer but leaves the box open, so the next A answers it.
- Yes and No wrap (each is the other's left and right), and DG_YesNo's switch handler (message 0x1C, `menu_switch`
  sound) ends with a `gcDoReturn` (0xA9232C) that runs once per focus move. It also runs while a box opens (the
  handlers' focus on NO).

What shipped (`eatlead_quit.cpp`, no data change, the 7 files are byte-identical):
- **Main menu box opens on NO:** its ShowDialog is consumed and the pause Quit to Desktop row's op is shown instead
  (same box, same question, the pause handlers that focus NO). That op lives in the .gam, not the front end map, so
  the old "nested handlers crash on front end unload" dead end does not apply (checked: NO, then New Game into level 1).
  YES still quits through the same YES hide and `g_confirm`.
- **B answers NO** on the boxes whose first focus is known: ours (main menu, Quit to Desktop) and the pause menu's
  own Quit and Restart (recognised by their ShowDialog positions, moved by the PC Settings insert). Those shows are
  run from the listener so the focus moves made while opening are not counted, then the focus is NO; each switch
  Return after that toggles it. A pad filter (after the keyboard's, so E and Esc-as-B count) turns a new B press into
  A when NO has the focus, or into Right and then A once the game reports the focus on NO; A is never pressed while
  the tracked focus is YES. B stays hidden from the game until released, so it doesn't reach the menu behind. Any
  other DG_YesNo keeps the game's own B (nothing).
- `eatlead_debug.pad_script` presses are injected after the pad filters, so the B tests use autoplay scripts
  (`port/tests/autoplay/quit_back_pad.txt`, `quit_kbm_back.txt`, `quit_back_pause.txt`, `quit_kbm_yes.txt`).

Found on the way: every map load is logged twice (two CreateFileA calls), so quit_suite U's ">= 2 front end loads"
passed with one load. U now counts main menu shows instead.

