# Review: PR #44, the mouse pointer hides on the controller (2026-12-11)

Branch `fix/cursor-hides-on-pad` at c18f914, reviewed in `/srv/apps/matt-hazard-wt/rv-cursor`, read only.
Linux Release build against sdk-shared-2 (306e250), -j2, one game at a time under `/tmp/eatlead-game.lock`.

**Verdict: merge** once the click/wheel run below is added to the suite (it's small; I'd also take it as a
follow-up). I found no way for the pointer to get stuck hidden on a path the player normally takes, and none
where it shows during mouse look. The Windows checks below still need doing on the PC before a release.

## What I ran
- Unit tests (`run_unit_tests.sh`): all pass, `cursor_logic_test` included.
- `cursor_suite.sh F S G`: 0 failures (22/22).
- A temporary run **C** of my own (front end: pad hides it, a left **click** shows it; pad hides it again, the
  **wheel** shows it): passes on the PR's build. Not committed. The text is in the "Run C" section below so
  the author can paste it in.
- Prompts and settings_menu suites: see "Other suites" at the end.

## Mutation test
- **Mouse button and wheel cut out of the event watch** (`SDL_EVENT_MOUSE_BUTTON_DOWN` / `SDL_EVENT_MOUSE_WHEEL`
  case removed in `Watch`). Built and ran C F S G: **F, S and G all stayed green**; only my run C went red (3
  failures). The suite never clicks or scrolls, so "a click or the wheel brings the pointer back" is covered only
  by the unit test of `Rule::OnMouseButton`, not by the code that feeds it. It's a fail-safe check (removing it
  doesn't crash anything, the pointer just stays hidden until the mouse moves), the kind that needs a test most.
  File restored exactly (`git diff` clean) and rebuilt.
- The launcher hooks (`NotePad` in the save picker, damage notice and shader screen) are not covered headless,
  as the PR says. `slots_suite.sh` picks by debug setting, not by pad. They are one line each and read right; I
  didn't mutate them, since no test could catch it. They go on the Windows list.

## Findings

### 1. (Should fix, small) Clicks and the wheel are untested end to end
See the mutation above. Add run C to `cursor_suite.sh` (below) and a line for it in `port/tests/README.md`.

### 2. (Low) A pad that reads "in use" at rest keeps hiding the pointer
`NotePad` fires on every pad poll where `IsPadInUse` is true, and `IsPadActive` is a level test (any button
held, a stick past a quarter deflection, a trigger over 30/255). A pad with a badly drifting stick, a trigger that
doesn't return to zero, or a wheel or pedals that the SDK sees as a pad hides the pointer again on the next poll
after every mouse move. For a mouse player with such a device plugged in, the pointer is effectively gone in
every menu. The same signal already holds the prompts and the device switch on the pad (so mouse look is broken
for that player anyway), and `notes/cursor.md` mentions the drift. So this is not new breakage, but it's worth a
line in the playtest notes. If it ever comes up, the fix is to hide on pad *changes* (a new button press, a
stick or trigger moving), not on a pad that stays where it is.

### 3. (Low) Sub-4 px motion with the SDK's idle timeout on: the pointer flashes
Only when `ui.cursor_timeout` is on (off by default). If the timeout has hidden the pointer and then the pad
hides it by the rule, a desk bump under 4 px makes the SDK show it (any motion clears its timeout state), and
the port hides it again only at the next `Tick`, up to 250 ms later. On the launcher's screens `Tick` doesn't
run (it's in the game's input hook), so there it stays shown until the next pad or key. That's harmless, since
a visible pointer was the old behaviour. A fix, if wanted: when hidden and the motion is under the threshold,
`Post(false)` from the watch. The post runs after the SDK has dealt with the event.

### 4. (Note, not a bug) Leaving mouse look moves the pointer, and on Windows that counts as mouse use
When relative mode ends, SDL warps the pointer back to where it was (`SDL_SetRelativeMouseMode(false)`, then
`SDL_PerformWarpMouseInWindow`), and `WIN_WarpMouse` sends a motion event for it. On Windows the real pointer
sits at the window centre during mouse look, so with an anchor set there, the warp is "travel" and shows the
pointer. This only happens if the mouse moved after the last key, and moving the mouse during mouse look *is*
using the mouse. On Linux/X11 the same outcome comes from the motion itself (run G: "the mouse in mouse look:
the rule shows it"). Escape resets the anchor, so the PR's case "Escape to pause: stays hidden until the mouse
moves" holds unless the mouse moves between Escape and the pause. The same outcome by another route, so it goes
on the Windows list only.

## The brief's questions
- **Stuck hidden, windowed / other monitors:** no. SDL on Windows sets the null cursor only while the pointer is
  over its window (`WIN_ShowCursor` calls `SetCursor` only with mouse focus, and `WM_SETCURSOR` handles only
  `HTCLIENT`). Other windows set their own cursor. Re-entering the window sends motion, and from there a
  4 px move shows it.
- **Alt-Tab:** Alt is a key, so it hides the pointer over the game, which is harmless. Outside, the pointer is
  the desktop's. Coming back by a click shows it at once. Coming back by Alt-Tab, the first move shows it.
- **Windows file picker:** on its own thread and its own (unowned) window, and the game window keeps pumping,
  so moving over the game shows the pointer again. Over the picker it's always the picker's cursor.
- **"Permanently delete?" / Recycle Bin question (`SHFileOperationW` with `FOF_WANTNUKEWARNING`,
  save_slots.cpp):** the one case worth a Windows look. The delete runs on a worker thread, but the picker's
  thread **joins** it, so the game window stops pumping while the shell's question is up. If the pad started the
  delete, the pointer is hidden over the game window, and moving it there produces no SDL events, so it can't
  come back over the game. It shows normally over the shell's dialog, and the dialog takes the keyboard. It only
  appears where the Recycle Bin can't be used (rare). If the dialog could come up behind a fullscreen game
  window, that's a problem with or without this PR. The iso_cleanup `IFileOperation` runs on a worker the wizard
  doesn't block on, from my reading.
- **ImGui text boxes (report dialog, slot rename):** typing hides the pointer, a 4 px move or a click shows it.
  That's what Windows' own "hide pointer while typing" does. No ImGui backend calls `SDL_ShowCursor` each frame
  (the SDK draws no ImGui cursor and has no `imgui_impl_sdl3`). I checked, so there's no fight there.
- **Stuck visible during mouse look:** no. `Decide` never shows the pointer while the requested pointer mode is
  not free, and SDL hides it in relative mode whatever `SDL_ShowCursor` says (`relative_mode_hide_cursor`,
  default on). For the SDK's fallback without relative mode, the SDK hides it itself and the port won't show
  it. Run G covers it.
- **Fighting mouse look capture:** no. The port never touches capture, relative mode or the pointer mode, only
  visibility. `Reassert` / `Tick` hide only while the rule is hidden, and only when SDL shows the pointer.
- **Fighting the idle timer:** only finding 3. The port shows the pointer again only on the change to "mouse
  used", and then only if SDL has it hidden, so it never undoes the timer's hiding on later checks.
- **Jitter threshold:** 4 px Manhattan distance from the first motion after hiding, in desktop coordinates, is
  sane. A 2 px bump doesn't show it (run F), and a deliberate move always does. Desktop coordinates mean a
  fullscreen toggle under a still mouse isn't "movement". An exclusive-fullscreen mode change that rescales the
  desktop would be, which is harmless.
- **Thread safety:** fine. `Rule` is behind `g_mutex`, and no SDL call is made under it. On Windows SDL sends
  relative-mode mouse input from its own `SDLRawInput` thread, so the watch does run off the UI thread there.
  `Post` handles that with `PostTask`, and all SDL cursor calls happen on the UI thread in `Apply`. The
  `Hidden()`-then-`Note` gap is harmless (the worst case is one extra anchor or one no-op post).
  `g_ui`/`g_input` are set in `OnInit` before any thread uses them. `g_last_check_ms` is touched only by the
  game thread. SDL3 is a shared library on every platform in the SDK (`SDL_SHARED ON`), so the port's
  `SDL_HideCursor` acts on the same SDL instance as the SDK's driver.
- **Before the window exists:** `Apply` returns early without a window, so a change then is dropped. Input
  can't arrive before the window, so I see no real path to this.

## Needs a Windows check (PC)
The PR's list, plus:
- With the mouse: a left click and the wheel (no movement) bring the pointer back after the pad hid it.
- The save picker driven by the pad (rename, delete), the damage notice, and "Preparing shaders": the pad hides
  the pointer and the mouse brings it back. These hooks have no headless coverage.
- Windowed, the pointer parked on a second monitor, the pad used (if the game reads the pad without focus): the
  desktop pointer on the other monitor must stay visible.
- Gameplay with the mouse: WASD, keep moving the mouse, then let a cutscene or a load take mouse look away (no
  Escape). Note whether the pointer appears; either is acceptable, but record which (finding 4).
- If a slot can be deleted somewhere without a Recycle Bin (a USB stick or second drive set as the slot folder,
  portable mode): start the delete with the pad and check that the "delete permanently?" question appears in
  front of a fullscreen game and can be answered.
- With `ui.cursor_timeout` set to a few seconds: let it hide the pointer, use the pad, bump the mouse slightly.
  A brief flash is acceptable (finding 3).

## Run C (for cursor_suite.sh, before the `S)` case)
```
  C) f=$(script C "$TITLE
marker mouse first
wait 3
marker pad
press START
wait_for $HIDDEN_PAD 10
wait 1
marker click
wait_for $SHOWN 10
wait 1
marker pad again
press START
wait_for $HIDDEN_PAD 10
wait 1
marker wheel
wait_for $SHOWN 10
wait 1
marker end
quit")
     ( await C "MARKER mouse first" 300 && focus C && move
       await C "MARKER click" 60 && xd click 1
       await C "MARKER wheel" 60 && xd click 5 ) > "$out/C.driver.txt" 2>&1 &
     driver=$!
     boot C 360 "$f"; wait $driver
     check "the script ran without failures" C has "autoplay: finished, 0 failure\(s\)"
     window_has "a click shows it" C "MARKER click" "MARKER pad again" "$SHOWN"
     window_has "the wheel shows it" C "MARKER wheel" "MARKER end" "$SHOWN" ;;
```
Also add C to the default `${*:-F S G}` list and to the usage comment.

## Other suites
On the PR's build (restored after the mutation, rebuilt), one at a time under the lock:
- `prompts_suite.sh`: 0 failures, 42 passes (R 3, O 2, P 5, E 3, M 5, X 9, K 15). K passed in full this time.
- `settings_menu_suite.sh`: 0 failures, 85 passes (runs A C I K L N O P R T V W).
