# Mouse pointer hides on the controller (2026-12-11)

Playtest bug: after using the mouse, switching to a controller left the mouse pointer on screen.

## Which pointer
The operating system's arrow, through SDL (the SDK's `SDL3UIDriver::SetCursorShape`). The port draws no pointer
of its own, and the SDK's ImGui doesn't draw one either (`io.MouseDrawCursor` is off), so PC Settings and the
launcher's screens show the same OS arrow. The SDK only hides it in two cases:
- mouse look (`PointerMode::kLocked`, SDL relative mode), which `eatlead_kbm` asks for in gameplay while the
  keyboard and mouse are in use;
- `ui.cursor_timeout` (PC Settings "Hide the mouse cursor"), after the mouse has been still that long. Off by
  default.

So it showed in every place the pointer is free: the launcher's save picker, damage notice and "Preparing
shaders" screen, the title and main menu, the pause menu, PC Settings, and gameplay with a controller (pad
players never get mouse look). With the timeout off, it never went away.

## The fix
`port/src/eatlead_cursor.cpp`, with the rule in `eatlead_cursor_logic.h` (unit tested):
- A key or the controller hides the pointer; moving the mouse (4 pixels from where it was when it hid, measured
  on the desktop so a desk bump or a window resize doesn't count), a mouse button or the wheel shows it again.
  Before any input it shows, as before.
- The keyboard and mouse come from an SDL event watch, which sees them before the SDK, including while an ImGui
  screen (PC Settings, the launcher) holds them from the SDK's listeners.
- The controller comes from the same place the button prompts learn it: `eatlead_kbm`'s pad filter in the game
  (`IsPadInUse`, which runs before the PC Settings menu's filter, so the menu's pad use counts), and the pad
  reads of the launcher's own screens (save picker, damage notice, shader preparation).
- It only ever adds hiding. It shows the pointer again only when the mouse was just used, and never in mouse
  look (the SDK's applied pointer mode is not free), so mouse look stays captured and hidden and the SDK's idle
  timeout keeps working.
- Leaving mouse look, the SDK shows the pointer. `eatlead_kbm` calls `cursor::Reassert()` straight after it
  changes the pointer mode, and every frame `cursor::Tick()` checks four times a second, so anything else that
  shows it behind the port's back is undone while the keyboard or pad was used last.
- SDL only hides the pointer over the game's window: in windowed mode the desktop's pointer is untouched
  outside it.

The prompts' device switch (`DeviceSwitch`) is not reused as is: it puts the keyboard and mouse together, and
`eatlead_kbm.mode` can pin it. The pointer follows the last device whatever the mode, and the keyboard hides it.

## Tests
- `port/tests/cursor_logic_test.cpp`: the rule and the hide/show decision.
- `port/tests/headless/cursor_suite.sh` (F front end, S PC Settings, G gameplay): pad from autoplay, mouse and
  keys from xdotool on the suite's own Xvfb, so SDL's real event path runs. The log lines give SDL's state.

## Needs a Windows check
- Front end and pause menu: use the mouse, then the controller: the pointer goes; nudge the mouse: it comes back.
- Same in PC Settings (opened with the mouse, then driven with the pad), and in the save picker (Settings >
  choose on next start) and on the "Preparing shaders" screen.
- A key on the keyboard hides it too (typing in the save picker's rename field, then reaching for the mouse).
- Gameplay with the mouse: mouse look still locks and hides it; Escape to pause: it stays hidden until the mouse
  moves.
- Windowed mode: with the pointer hidden by the pad, move the mouse out of the window: the desktop pointer shows
  outside; back inside it shows (the move shows it).
- Fullscreen on/off from PC Settings with the pad: the pointer should not reappear by itself.
- A controller with a drifting stick (over a quarter deflection) would keep hiding it, as it keeps the prompts
  on the pad.
