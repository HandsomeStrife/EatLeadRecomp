# Review: PR #41, Report a problem in the game (feat/report-in-game, head 6a8b2a7), 2026-12-11

Independent review. Read-only on the branch; every temporary mutation was restored (`git status` clean after each).
Dan's Windows PC was not used (another worker holds it).

## Verdict: not yet. One fix (Esc in the text box), one test, then merge

The privacy design holds up, and nothing I tried hangs or crashes the game. The setup screens' link still works and now
has the fallback too. One real bug: **Esc while typing silently erases the description and leaves the dialog open**
(finding 1). That's the opposite of what the PR, the notes and the Windows checklist say. It loses exactly what the
feature exists to collect. Fix that, add the one-line `.log` filter test (finding 2), and merge. The rest are small and
can follow.

## Findings

### 1. Esc while typing erases the typed text, doesn't close the dialog (bug, fix before merge)
`DrawReport` (`port/src/eatlead_settings_menu.cpp`, the block after `InputTextMultiline("##what", ...)`) checks
`typing && IsKeyPressed(Escape)` *after* the text box has run. In ImGui 1.92.5 (`imgui_widgets.cpp:5100`) the box itself
takes Esc first. Without `ImGuiInputTextFlags_EscapeClearsAll` it sets `clear_active_id = revert_edit = true`. The text
goes back to what it was when the box was activated, and the box deactivates. It returns true, so
`g_menu.SetReportText` copies the empty text into the menu too. Then `IsItemActive()` is false, `typing` is false, and the
dialog's Esc handler never runs.

Proof: a small harness (the dialog's exact block, real ImGui 1.92.5 from sdk-main2, no backend). Focus the box, type
"It froze", press Esc:
```
typed: 'It froze' typing=1
  changed -> menu text = ''
after Esc: buf='' typing=0 dialog_cancels=0 tab_ends=0
```
Tab works as intended (`buf='It froze' ... tab_ends=1`).

What the player sees: with a keyboard, the box takes typing as soon as the dialog opens. A player who types, presses Esc
to "stop typing" (normal in games), then picks Save gets a report **without their description**, and nothing says so.
Someone who meant to cancel needs a second Esc. Headless can't catch this because the panel isn't drawn.

Fix: handle Esc *before* the text box while it's active (`g_report_typing` from the last frame plus
`IsKeyPressed(Escape)`). Then do what the PR promises (cancel the dialog), or end typing and keep the text, the same as
Tab. Either one, but never discard silently. Ending typing and keeping the text is the kinder choice. The hint string
could then mention Esc as well as Tab.

### 2. The `.log`-only filter on the logs folder is untested (test gap; this is the title.ico guard)
What goes in the zip is an allow-list: `eatlead.toml`, `install.toml`, the updater's `journal.toml` and `check.toml`,
and the 3 newest `*.log` files from `LogFolder()`. PR #40 writes `title.ico` to `local_root` (not `logs/`). So no
disc-derived file can get in today, even with `--app.log_root` pointed at `local_root`, because only `.log` files are
taken. But the extension check is the only guard. **Mutant: `it->is_regular_file(ec) && it->path().extension() ==
".log"` → `it->is_regular_file(ec)`: all 218 launcher tests still pass.** Add a `title.ico` (or any non-.log file)
to the log folder in `report_zip_contents`, and check that it's absent.

### 3. Two reports finishing in the same second share one name (minor)
The zip name has one-second resolution, and `mz_zip_writer_init_file` overwrites. Probe: two `WriteProblemReport`
calls at once into one folder, with different descriptions. Both return success with the same path, and only one zip
survives (it was intact all 8 times). In the game this needs a slow first write, B, reopen and save again, with both
finishing in the same second. That's unlikely, but the dialog would then say "Saved X" twice for one file. A `-2` suffix
or an exclusive create (`fopen "wx"`) fixes it, and also covers a double click on the setup screens' link.

### 4. Close-and-save-again stacks writer threads (minor, by design)
B leaves "Saving..." at any time (good), but the old thread keeps running, and nothing stops a new save. With a Desktop
that never answers, every close-reopen-save adds a blocked thread holding up to ~12 MB of log text. It's bounded only by
the player's patience. That's acceptable. The PR's "a running save can't start another" holds only within one
dialog: a closed and reopened dialog can start another.

### 5. Small things
- `OpenFolder` calls `ShellExecuteW` on a fresh thread without `CoInitializeEx`. Microsoft's guidance is to initialise
  COM first, because shell extensions may need it. Add `CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED |
  COINIT_DISABLE_OLE1DDE)` in that thread (Windows check below).
- Quitting while a write is mid-flight (not blocked) leaves a detached thread that may log during static destruction.
  The window is tiny and I couldn't trigger it on Linux; noted for completeness.
- German `report.fallback`, "daher wurde **er** stattdessen ... gespeichert", reads as "the Desktop was saved", and
  French "**il** a été enregistré" has the same problem. Name the report ("der Bericht" / "le rapport").
- The writer's error line is English in all languages (documented in `ReportOutcome`). Fine for testers.
- The setup screens' link still writes synchronously on the UI thread and doesn't call `rex::log::Flush()`, which was
  true before this PR too. A hung OneDrive Desktop still freezes the setup window, and `Flush()` is a free one-liner.
- Both surviving logic mutants are harmless: `OnReportDone` without the `state_` check, and not clearing `report_text_`
  on open. The panel re-sets both when the dialog opens.

## The focus areas, briefly
1. **Privacy:** `system.txt`, the toml files and the logs all go through `ScrubPersonal`. `what-happened.txt` is the
   only unscrubbed entry, and `system.txt` only points at it (the "description in system.txt" mutant is caught). The
   typed text never reaches a log: only its length, in `settings_menu: report N: saving (… bytes)` and
   `launcher: ... writing (… bytes typed)`. Effect strings carry no text, and suite E checks the log. Nothing is sent.
   `OpenFolder` refuses anything that isn't a directory. No disc-derived file can be included (finding 2 for the test).
2. **Can't hang or crash:** the write runs on a detached thread that owns its job through `shared_ptr`. The outcome is
   published with release/acquire, and the serial drops stale results (mutant caught). **Hang test** (mine): the
   report folder filled with FIFOs at every possible zip name for 15 minutes, so `fopen` blocks forever, like a hung
   OneDrive. Save, B while saving, reopen, save again, close the menu, wait, quit. Both writers stayed blocked (2
   "writing" lines, no outcome, no zip). The game went on, and the quit exited with code 0 after 48 s. Disk full: miniz
   fails, the half zip is removed, the fallback is tried, and both errors plus the logs folder are shown (by reading,
   not run). Everything thrown in the writer becomes an error (thread lambda, `WriteProblemReport` and thread
   creation are all wrapped).
3. **Input:** while typing, the SDK holds key-downs from the keyboard-and-mouse layer (`IsOverlayCapturingInput`), and
   key-ups always pass, so no keys get stuck. `KeyboardNav` is skipped. After the dialog closes, `g_report_typing`
   resets and ImGui drops the dead active id after one frame. B on a pad works in every phase ("one B per step" in
   suite E). Pad-only: kind by left/right/A, box left empty, Save; all reachable. Esc: finding 1.
4. **Strings:** all 30 new keys exist in all 5 languages (the logic test checks `IsComplete`). Fit, by arithmetic at
   1080p, Deck 1280×800 and 800×600: the plates fit. The tightest is the dialog's height at 4:3 or 5:4 in French or
   German, about 0.83–0.95 of the screen. `AlwaysAutoResize` is capped at `h*0.95` with no scrollbar, so Save/Cancel
   could be clipped at the bottom on small 4:3 windows. Needs a look on Windows.
5. **Setup-screen link:** same `MakeReportContext`, plus the fallback, plus "in <folder>" when it fell back. It builds;
   `WriteProblemReportToFirst` is covered by the launcher tests.

## What I ran
- Fresh builds: game (preset linux-amd64 Release, sdk-shared-2, -j4) OK; launcher tests (clang-20) OK.
- Launcher tests: 218/218. `run_unit_tests.sh`: all pass.
- `settings_menu_suite.sh` (all 15 runs, fresh output dir): **106/106 pass, 0 failures**, including E (16 checks) and F (5).
- Launcher mutants: `.log` filter removed, **survived** (finding 2); description copied into `system.txt`, caught;
  folder check removed, survived (redundant: miniz fails on the same path anyway).
- Logic mutants: serial check removed, caught; English kind name → French, caught; `state_` check removed, survived
  (harmless); text not cleared on open, survived (harmless).
- Probes: `ReportFallbackFolder` for `/a/b/logs`, `/a/b/logs/`, `logs` (→ temp/EatLead-reports), `/` and `/logs`
  (→ `/reports`, which fails cleanly). Concurrent writes (finding 3). The ImGui Esc/Tab harness (finding 1).
- Hang test (FIFO Desktop, two saves, quit): passes, as above.

## Needs a Windows check
- After the finding 1 fix: type, press Esc. The text is kept (or the dialog closes, whichever was chosen), and the next
  Save has the text.
- The dialog at 1080p, 4K, and a small 4:3/5:4 window in French and German: the Save/Cancel row isn't clipped, and long
  "Saved … in …" paths wrap.
- Typed keys press nothing in KBM mode, Tab ends typing, Enter on the box starts it.
- A real Desktop, a OneDrive Desktop (online and offline), and a non-ASCII user name in the path.
- **Open folder** from fullscreen (and with COM initialised, if added). The current log is readable while the game
  writes it (it's in the zip).
- Steam Deck on-screen keyboard. The wiki page "Reporting a problem" needs the README's update.
