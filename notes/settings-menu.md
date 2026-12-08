# PC Settings menu: design (2026-12-08)

Design only, nothing built. It covers:

- where the menu lives;
- which options it shows, and when each one takes effect;
- reset to our defaults;
- navigation with a pad, the keyboard and the mouse;
- the 5 languages.

Facts come from main at `de93887`, the SDK fork at `65a50da` (`/srv/apps/matt-hazard-wt/sdk-depthbias`),
`feature/fov-subtitles` (`eatlead.fov`), the presenter notes (`notes/presenter-fsr.md`), and the game data on the disc.
"Verify" marks a point that needs a runtime check before or during implementation.

## TL;DR

- **Entry:** one new row, **PC Settings**, at the end of the game's own **Options** dialog (`DG_Options`). The main
  menu and the pause menu both open that same dialog, so one data patch in the `.gam`, made the way Quit Game is
  made, reaches both menus. There is no third frame stretch and no second slot or instance-size surgery on the main
  and pause menus.
- **The page itself:** our own panel, drawn with ImGui and styled like the game's menus:
  - dark brown plates, a bright cream plate with dark text on the focused row;
  - the game's button prompts in the footer.
  - It is curated and localised, and the pad drives it fully.
  - It is not built from game widgets (reasons in section 3), and it is not the SDK's F4 overlay. The F4 overlay
    stays as the raw "everything" tool for developers.
- **Apply:** each row is labelled **Now**, **Next level**, or **Restart**. When changes are waiting for a restart, a
  banner offers **Restart now**: save the config, start a new process with `RestartProgram` (it already exists in the
  updater), then leave through the Quit route. From a level, it asks first, because progress since the last
  checkpoint is lost.
- **Reset:** "Default" means **our** shipping defaults: `kTitleSettingDefaults` in `main.cpp`, otherwise the
  setting's registered default. It does not mean the SDK's. This needs a small SDK fix (review-sdk D3) or a reset
  table in the port; section 7.
- **Languages:** the panel uses the language the game itself loaded. We know it from the `.loc` path the game opens:
  `Games\<eng|fre|ger|ita|spa>\`. Strings live in one table in the port, about 150 strings per language. A system
  TTF covers the accented Latin characters.

## 1. Every option, and when it takes effect

Debug-only settings are not shown (list in section 9). The columns are:

| Column | Meaning |
|-|-|
| **Applies** | Now; Next level (the game reads it at level start); or Restart (`kRequiresRestart` or `kInitOnly`; `kLockedInGame` counts as Restart for the player) |
| **Default** | Our shipping default |

### Display
| Row | Setting | Control | Values | Default | Applies |
|-|-|-|-|-|-|
| Frame rate | `eatlead.fps` | choice | 30, 60 | 60 | Restart |
| Window mode | `ui.fullscreen`, `ui.fullscreen_exclusive` | choice | Windowed, Borderless fullscreen, Exclusive fullscreen | Borderless | Now (verify exclusive) |
| Display | `ui.monitor` | choice | monitors found | 0 | Now (verify) |
| VSync | `gpu.vsync` | toggle | | On | Now (verify) |
| Frame limit | `gpu.frame_limit` | choice | Off, 30, 60, 120, 144, 165, 240 | Off | Now (verify) |
| Allow tearing / VRR | `gpu.d3d12.allow_tearing` | toggle (Windows) | | On | verify |
| Keep aspect ratio | `gpu.xenos.present_letterbox` | toggle | | On | Now |

### Graphics
| Row | Setting | Control | Values | Default | Applies |
|-|-|-|-|-|-|
| Resolution scale | `gpu.resolution_scale_x` and `_y`, always set together | choice | 1x (720p), 2x (1440p, supersampled), 3x | 2x | Restart; re-optimises shaders, about a minute (installer.md) |
| Texture filtering | `gpu.anisotropic_override` | choice | Game's choice, Off, 2x, 4x, 8x, 16x (-1, 0, 2..5) | 16x | verify: likely new samplers only, so Next level |
| Upscaler / sharpening | `gpu.xenos.present_effect` | choice | Bilinear, FSR, CAS | Bilinear | Now (presenter branch) |
| Sharpness | `present_cas_sharpness` for CAS, or `present_fsr_sharpness_reduction` for FSR, shown as one 0-100 % slider (FSR inverted) | slider | | CAS 0, FSR 0.2 stops | Now; shown only for FSR or CAS |
| FSR passes | `present_fsr_max_upsampling_passes` | slider, Advanced | 1-4 | 4 | Now |
| Dither | `gpu.xenos.present_dither` | toggle, Advanced | | Off | Now |
| Anti-aliasing (FXAA) | `gpu.xenos.swap_post_effect` | choice | Off, FXAA, FXAA Extreme | Off | Restart |
| Field of view | `eatlead.fov` (feature/fov-subtitles) | slider | 50-110 | 60 | Now, gameplay camera only |
| **Advanced:** render path | `gpu.d3d12.render_target_path` | choice (Windows) | Auto, RTV, ROV | RTV | Restart (`kInitOnly`) |
| **Advanced:** decal depth fix | `gpu.xenos.depth_bias_shader_offset` | toggle | | On | verify; shown only with RTV |

The Advanced rows sit behind a collapsed "Advanced" header with a one-line warning. The texture cache size and the
readback settings are not shown: they are internals.

### Controls (keyboard and mouse)
| Row | Setting | Control | Values | Default | Applies |
|-|-|-|-|-|-|
| Keyboard and mouse | `eatlead_kbm.mode` | choice | Auto, Always, Off (`auto`, `kbm`, `pad`) | Auto | Now |
| Mouse aim | `eatlead_kbm.aim` | choice | Direct (`raw`), Through stick (`stick`) | Direct | Now |
| Sensitivity | `eatlead_kbm.sensitivity` | slider, log scale, shows the value | 0.0005-0.5 °/count | 0.012 | Now |
| Zoom sensitivity | `eatlead_kbm.zoom_sensitivity` | slider | 0.05-2.0 × | 0.5 | Now; Direct aim only |
| Stick turn rate | `eatlead_kbm.stick_turn_rate` | slider | | 55 °/s | Now; Through stick only |
| Invert mouse Y | `eatlead_kbm.invert_y` | toggle | | Off | Now |
| Aim assist with mouse | `eatlead_kbm.aim_assist` | toggle | | Off | Now |
| Walk speed | `eatlead_kbm.walk_scale` | slider | 10-100 % | 45 % | Now |
| Shift / Ctrl / Alt do | `eatlead_kbm.shift`, `.ctrl`, `.alt` | choice of action | binding names | Sprint (lb), Crouch (l3), Walk | Now |
| Keys in button prompts | `eatlead_kbm.prompt_icons` | toggle | | On | Now |
| Prompt font | `eatlead_kbm.prompt_font` | Advanced, file path | | system font | Restart |

### Key bindings (`eatlead_keys.*`, 21 actions)
- **Rows:** one per action, in the game's own action names:
  - A (cover / accept), B (change cover), X (use / melee), Y (point to cover), LB (sprint), RB (reload), LT (zoom),
    RT (fire), L3 (crouch), R3 (camera), START (pause), BACK;
  - the four D-pad actions (weapons);
  - move forward, back, left and right;
  - walk.
- **Values:** each row shows its keys as chips, for example `Space` `Return`.
- **Duplicates:** a key also bound elsewhere gets a warning mark. The SDK overlay already counts these
  (`settings_overlay.cpp:424`).
- **Applies:** Now.
- **Defaults:** the `kBindingConfigs` defaults in `eatlead_kbm.cpp`.

### Gameplay
| Row | Setting | Default | Applies |
|-|-|-|-|
| Skip intro movies | `eatlead.skip_intro` | On | Restart |
| Skippable cutscenes (START, then Y) | `eatlead.always_skippable_cutscenes` | On | Now |
| Faster level loads | `eatlead.no_min_load_time` | On | Restart |
| Faster saves | `eatlead.no_save_message_hold` | On | Now |
| Pause when the window loses focus | `eatlead.pause_on_focus_loss` | On | Now |
| Mute when the window loses focus | `apu.mute_unfocused` | On (set by eatlead_focus) | Now |
| Quit items in the menus | `eatlead_quit.menu_items` | On | Restart (`kLockedInGame`) |

### Updates and game files
| Row | Setting | Default | Applies |
|-|-|-|-|
| Check for updates at start | `updater.check_on_startup` | On | Next start |
| Update channel | `updater.channel` (Stable, Beta) | Stable | Next start |
| Hours between checks | `updater.check_interval_hours` (1-168) | 6 | Next start |
| Keep the previous version | `updater.keep_previous_version` | On | Next start |
| **Button:** Roll back to the previous version | `updater.rollback_on_next_start` | | Restart; confirm first |
| **Button:** Verify game files | `installer.verify_on_next_start` | | Restart, about a minute |
| **Button:** Open the install wizard | `installer.run_wizard` | | Restart |

- The page footer shows the version and git hash, as the log header does.
- A "Check now" button would need the update flow in game. It is left out of v1.

**Not in this menu, on purpose:**
- The game's own options (Camera Invert, Camera Speed, the four volumes, Display Gamma, Controller Layout) stay in the
  game's Options, just above PC Settings. The Invert mouse Y help text explains that Direct aim ignores the game's
  Camera Invert.
- Subtitles: the game has no subtitle system (fov-subtitles.md section 2).

## 2. Where it lives

- **Recommended:** a **PC Settings** row at the bottom of `DG_Options`, below Controller Layout.
  - `DG_Options` is defined once in the `.gam` at 0xA87B5C-0xCEE3C4.
  - The front end's Options row and the pause menu's Options row both show it. The headless glyph test logged
    `<Initiator>.Show( DG_Options` from the pause menu, and the front end map refers to it by GUID.
  - It is already a scrolling list: `UI_Var_Menu` with `CurItemIndex`, `NumItems` and `ItemHeight`, plus filler rows.
    A ninth or tenth row needs no frame stretch, if `NumItems` is data or counted (verify).
  - Clone the **Controller Layout** row: a plain button that opens a sub-dialog, so it has the right look and focus
    plates. Change its label to "PC Settings" in 5 languages (a new `DG_Options` string, the same `.loc` edits as
    Quit). Link it below Controller Layout, and wrap round to the top row.
  - The lessons from Quit apply: check the slot count and instance size (`+0x58` headroom), and keep the row's depth at
    least 1 in front of anything behind it.
- **Alternative**, if Dan wants it visible at the top level: a sixth main menu row and a fifth pause row.
  - The main menu frame is already stretched for Quit Game. A sixth row needs either a second stretch or shorter rows.
  - The pause menu also needs another slot and more headroom.
  - It doubles the data work for no gain in reach, so it is not recommended.

### How the row opens the panel
- The cloned row's `ShowDialog` stays in the data, so nothing new has to load. The runtime recognises that one op
  object by its stream position while the `.gam` loads, exactly as Quit does (`sub_82099640`).
- **Extend `eatlead_dialog_ops`:** a listener may return *consumed*, and then the hook does not call the game's
  `Execute`. The game never shows a dialog, `DG_Options` stays as it is with PC Settings focused, and we open the panel.
  - Today the listeners return `void`. Quit and the glyphs would return *not consumed*.
- **Input while open:**
  - A pad filter (`eatlead_pad`), added last, sees the merged pad, keys included, and feeds the panel. It then
    zeroes the pad for the game, so `DG_Options` gets no A, B or D-pad presses.
  - On close, the filter keeps the pad zeroed until every button is released, so the B that closed the panel does not
    also close Options.
  - Mouse and keyboard reach ImGui directly through the SDK's ImGui host. While the panel is open the port's KBM layer
    must not turn the mouse into camera motion: gate `eatlead_kbm` on "panel open".
- **The game behind the panel:**
  - From a level, the game is already paused (pause menu, then Options).
  - From the front end it idles in `DG_Options`. Verify that no attract movie or timeout fires after a few minutes of
    no input. If it does, the filter can feed a harmless "pad connected, no buttons" state.

## 3. Why not build the page from game widgets

Building every option as a native row is possible in principle: `DG_Options` has `TP_Checkbox` and `TP_Slider`
templates, and Quit shows that rows can be cloned and served without touching the disc. It loses on almost every
point:

- **Count:** about 45 rows plus 21 bindings. Each one is data surgery plus localised strings for its label and every
  value text: "2x (1440p)", "FSR", "Borderless" and so on, ×5 languages.
- **Bindings:** a binding row needs key capture and several keys per action. The game's UI has nothing like it.
- **Binding the values:** the game's checkbox and slider scripts write to profile variables. Each native row would need
  a hook to sync it with an `ISettingsRegistry` value, both ways, plus help text the game has no place for.
- **Restart and Advanced:** the restart labels, the banner, conditional rows ("only for FSR") and the Advanced section
  have no game equivalent.
- **Cost of mistakes:** the Quit work hit a crash on dialog unload, slot collisions, an instance-size overflow and a
  depth problem that showed only on D3D12, all for two rows.

The SDK's F4 overlay also loses as the player-facing page:

- it lists every setting of every SDK module by raw name (`gpu.xenos.present_fsr_sharpness_reduction`), in English;
- it has no pad navigation (no `ImGuiConfigFlags_NavEnableGamepad` in `imgui_host.cpp`);
- its Reset goes to the SDK's default (D3).

It stays as the developer tool.

So the panel is ours: the **entry** is native (a game row, game strings, the game's focus plates), and the **page** is
ImGui, styled to sit visually inside the game.

## 4. The panel

```
 PC SETTINGS                                  [LB] Display  Graphics  Controls  Keys  Gameplay  Updates [RB]
 ┌──────────────────────────────────────────────────────────────────────────────────────────────┐
 │ Frame rate                         <  60  >                                         Restart  │
 │ Window mode                        <  Borderless fullscreen  >                               │
 │▓Resolution scale                   <  2x (1440p)  >                                 Restart ▓│  focused row: cream plate
 │ Texture filtering                  <  16x  >                                                 │
 │ ...                                                                                          │
 └──────────────────────────────────────────────────────────────────────────────────────────────┘
  Renders the game at twice the resolution in each direction, then scales it down: sharper, slower.  (help line)
  ⚠ 2 changes apply after a restart.          [X] Restart now
  (A) Select   (B) Back   (Y) Default   (LB/RB) Page
```

- **Pages:** Display, Graphics, Controls, Key bindings, Gameplay, Updates. LB/RB or Q/E switch pages; the mouse can
  click the tabs.
- **Rows:**
  - label on the left, value on the right; a choice shows `< value >`;
  - a slider bar, drawn like `TP_Slider`, with the number shown;
  - a toggle shows On or Off;
  - an applies-tag on the far right: blank for Now, "Restart" or "Next level" otherwise;
  - a small dot on a row that differs from our default.
- **Help line:** shows the focused row's description, translated. It is not the setting's English description string.
- **Style:**
  - colours taken from the menu art: dark brown plates, a cream focus plate with dark text, metal grey borders;
  - square corners, the system bold sans font (the same one the glyphs use);
  - sized from the window height, so it reads the same at 720p and 4K;
  - drawn over the game with a dimmed backdrop.
- **Button prompts:** the glyph module's button art, shown as A/B/X/Y in pad mode and as keys in KBM mode. They follow
  `kbm::PromptsWantKbm()`, like the game's own prompts.
- **Rows with rules:**
  - a row that does not apply is hidden (zoom sensitivity under Through stick aim, sharpness under Bilinear, render path
    on Linux);
  - a row locked by a higher layer (`kLock`, or a command line value the session cannot override) is greyed out, with
    its reason in the help line.

## 5. Navigation

| Input | Pad | Keyboard (KBM layer on) | Keyboard (KBM off) | Mouse |
|-|-|-|-|-|
| Move | D-pad, left stick | the D-pad keys (arrows, 1-4) and WASD, through the pad | arrows, through ImGui keyboard nav | hover |
| Change value | D-pad or stick left/right | Left/Right, A/D | Left/Right | click the arrows, drag the slider |
| Select / toggle | A | Space, Return | Return | click |
| Back / close | B | Escape (START), Backspace (BACK) | Escape | the close button |
| Default for this row | Y | Q (Y) | Delete | right-click menu |
| Page | LB / RB | Shift (LB) / R (RB), plus Q/E on the tab bar | Ctrl+Tab | the tabs |
| Restart now | X, when the banner shows | F (X) | the button | the button |

- One input path: the panel reads the pad after the KBM filter, so the keyboard arrives as pad buttons. Without the
  KBM layer (mode Off), ImGui's own keyboard nav works. The two must not double-step: ignore ImGui key nav while the
  KBM mode is on.
- **Key capture (Key bindings page):**
  - A on a binding opens "Press a key or mouse button for <action>". This uses the SDK's `CreateKeyCapture`, which F4
    uses already.
  - The captured key is added to the action. Escape or pad B cancels.
  - X removes the last key on the row; Y restores the row's defaults.
  - From a pad alone a key cannot be captured; the dialog says so.
- **Repeat:** holding a direction repeats after 400 ms, then every 80 ms, as the game's menus do (verify by eye).
- **Closing:** B on the top level closes the panel and returns focus to the PC Settings row. Any change is saved to the
  config file as it happens (`ISettingsRegistry::Save`, as `launcher.cpp` does), so a crash loses nothing.

## 6. Apply now or restart

- The row's tag comes from the setting's mode: `kRequiresRestart` and `kInitOnly` mean Restart, and so does
  `kLockedInGame` for the player. A small table in the port overrides the tag where the truth is finer:
  - FOV: gameplay camera only;
  - anisotropic filtering: verify;
  - the updater rows: next start.
- **Changing a Restart row:** the value is stored at once, and `GetRestartPending()` lists it. The banner counts the
  pending changes and names them in its tooltip or help line.
- **Restart now:**
  1. Save the config.
  2. `RestartProgram(own exe, the original arguments)`: the updater's helper, moved to a shared place.
  3. Quit through the Quit route (`XLNI_DASH_ARCADE` + RequestExit, then `OnTitleExit`, then shutdown), so the game
     tears down normally.
  - From the front end it runs at once.
  - From a level it first shows a native-looking confirm: "Restart now? Progress since the last checkpoint is lost."
  - The new process waits for the old one to exit before taking the window and the audio. Verify that two instances
    cannot fight over the config or the shader cache. A short lock or retry may be needed.
- **Later:** settings change their value only for the next start, and the panel shows the value that will apply.
  Closing the game normally applies them.

## 7. Reset to OUR defaults

- **Our default:**
  - the value from `kTitleSettingDefaults` (`main.cpp`: RTV, decal depth fix, 2x2 scale, 16x anisotropic, the
    render-to-texture cache);
  - otherwise the setting's registered default, which is the port's for `eatlead*` scopes.
- **Problem (review-sdk.md D3):** `SettingBase::Reset()` commits the SDK default, and then `Save` drops it, so the
  "reset" is undone at the next start. Fix it in the SDK fork (preferred):
  - `Reset` removes the file and runtime layer values, so the highest remaining layer (title, environment, command
    line) wins again.
  - That is what "default" means for a project that sets title defaults. Small, testable, upstreamable.
- **Fallback, without an SDK change:** the panel resets with `SetText(kRuntime, ourDefault)`, using a table built from
  `kTitleSettingDefaults` and the registered defaults. The value is then saved explicitly, so a later change to a
  shipping default does not reach that player. That is the reason the SDK fix is preferred.
- **Reset scopes:** Y resets one row; "Reset page" sits at the bottom of each page; "Reset all PC settings" sits on the
  Gameplay page. The page and all-settings resets confirm first.
  - A reset of a Restart row joins the pending list like any change.
- **Bindings:** a reset restores `kBindingConfigs[i].defaults`, and the modifier keys go back to Sprint, Crouch, Walk.

## 8. Five languages

- **Which language:** the panel shows the language the game itself shows. The Quit code's `CreateFileA` hook already
  sees `Games\<lang>\0000000100000001.loc` opened, and the `<lang>` folder decides: `eng`, `fre`, `ger`, `ita` or
  `spa`, with English as the fallback.
  - A `eatlead.language` override (auto by default) is cheap to add. Verify that this is the only `.loc` the game
    loads.
- **Strings:**
  - one table in the port, `eatlead_strings.{h,cpp}` or a TOML resource;
  - one key per string, all five languages side by side, so a missing translation is a build-time test failure;
  - about 150 keys: page names, row labels, value names, help lines, prompts, banner, confirms, capture dialog;
  - action names for bindings come from the game's own Controller Layout strings (kbm.md section 7), so they match
    what the game shows.
  - The PC Settings row label itself goes in the `.loc` files, as Quit's labels do.
- **Key names** (Space, Shift, Mouse4): shown as the glyph module labels them on keycaps, usually the English
  keycap text.
  - A short list is translated where players expect it: Espace / Leertaste / Spazio / Espacio; Entrée / Eingabe /
    Invio / Intro; Échap / Esc; mouse buttons.
- **Font:** a system bold sans (Segoe UI, Arial, DejaVu Sans Bold), loaded with Latin-1 plus Latin Extended-A ranges,
  which covers é è ê à ç ü ö ä ß ñ ¿ ¡ « » and the French non-breaking space before ? and :.
  - The panel measures text, so long German labels wrap in the help line and do not clip in rows.
  - Value columns are sized to the longest value in the active language.
- **Translations:** drafts for French, German, Italian and Spanish are written alongside the English. They are marked
  for a native speaker's check before release, like the Quit strings, which were drafts too.
  - Terms follow the game's own `.loc` wording where it exists: its Options page has "Volume", "Inverser", and so on.

## 9. Hidden (debug) settings

Not shown. They stay reachable in F4 and on the command line:

- `eatlead.log_frame_stats`, `eatlead.autoplay`
- `eatlead_debug.pad_script`
- `eatlead_quit.debug_*`, `eatlead_focus.debug_*`, `eatlead_cutscenes.debug_*`, `eatlead_kbm.debug_*`
- `eatlead_game_state.log_*`
- `updater.skipped_version`, `updater.feed_url`
- SDK internals: caches, readback, memexport, `store_shaders` and similar

## 10. Work and tests

| Step | What | Rough size |
|-|-|-|
| 1 | SDK: `Reset` honours title defaults (D3), with a unit test | small |
| 2 | `eatlead_dialog_ops`: listeners may consume an op | small |
| 3 | Data: PC Settings row in `DG_Options` + `.loc` strings ×5, Python reference + byte check, as Quit | medium |
| 4 | Panel: pages, rows from a declarative table (setting, control, values, applies, visible-if), styling | large |
| 5 | Input: pad filter feeding ImGui and blocking the game, KBM gate, key capture, repeat | medium |
| 6 | Restart now: shared `RestartProgram`, confirm in a level, single-instance check | medium |
| 7 | Strings: table, language from the `.loc` path, font ranges, completeness test | medium |

**Tests:**
- unit tests for the row table and the string table, with every visible setting registered, every key in 5 languages,
  and the applies-tags matching the modes;
- headless: open Options, then PC Settings from the main menu and from the pause menu (the dialog-op log plus a
  "panel opened" log); change a Now setting and see it in the log; B closes the panel without closing Options;
- the Restart flow end to end;
- autoplay screenshots on the PC, where the panel is an overlay, so its log lines prove it was drawn (as for the KBM
  panel), and one desktop capture when the session is unlocked;
- a mutation test of "the game sees no input while the panel is open", which is load-bearing: a leaked B closes
  Options, and a leaked A could start New Game.

## Open questions for Dan

1. Inside Options (recommended), or top-level rows in the main and pause menus?
2. Should the window mode and frame limit live here or stay in F4 only? They are shown here in this design.
3. "Restart now" from inside a level: allowed with the confirm (this design), or front end only?
