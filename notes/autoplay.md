# Autoplay test harness

`--eatlead.autoplay=<path to a script>` runs a small text script against the game: timed pad, key and mouse input,
waits on time or on log lines, screenshots of the game's own presented frame, log markers, and quit. With the setting
empty (the default) nothing is registered and nothing runs.

## Commands

One command a line; `#` starts a comment line. Times are seconds (decimals allowed), at most 3600; a longer one is a
parse error.

| Command | What it does |
|-|-|
| `wait <s>` | Sleeps. |
| `press <button> [s]` | Presses a pad button for `s` (default 0.15), releases it, then waits 60 ms so the next press is a new edge. The press, and the release, each also last at least two reads of the pad by the game, so a slow frame on a loaded machine cannot swallow them (`stick` holds the same way). |
| `hold <button>` / `release <button>` / `release all` | Holds or releases pad buttons until told otherwise. |
| `stick <L\|R> <x> <y> <s>` | Pushes a stick (`x`, `y` in -1..1, up is +y) for `s`, then centres it. Other held inputs stay held. |
| `key <name> [s]` | Taps a keyboard key (default 0.1 s). Names are the SDK's: `W`, `Space`, `Return`, `Escape`, `Shift`, `F5`, `Up`... |
| `mousemove <dx> <dy> [s]` | Moves the mouse by counts, spread over `s` in 10 ms steps (all at once when `s` is 0). |
| `click <LMB\|RMB\|MMB\|Mouse4\|Mouse5> [s]` | Clicks a mouse button (default 0.1 s). |
| `screenshot <name>` | Writes the next presented frame to `<app.log_root>/autoplay/<name>.png`. |
| `marker <text>` | Writes `autoplay: MARKER <text>` to the log. |
| `wait_for <regex> <timeout>` | Waits for a log line matching the ECMAScript regex (everything between `wait_for` and the timeout). Any line written since the previous `wait_for` ended (or since the script started) counts, so an event that happened while an earlier command was still running is not missed. On timeout it logs the failure and carries on. Keep the regex simple: libstdc++'s `std::regex` is recursive and every new line is checked against all lines since the mark. |
| `press_until <button> <every s> <regex> <timeout s>` | Presses the button, waits up to `every` for a log line matching the regex, and presses again until it comes or `timeout` runs out (a failure). For menus that swallow presses while they are not ready yet. Two things to know: **it presses again whenever the line has not come within `every`**, so `every` must be longer than the screen's own reaction time, or a slow screen gets a second press (the suites use 3 to 4 s for menus, 2 s for a movie skip); and **like `wait_for`, it also accepts a matching line written since the previous `wait_for` ended**, before its own first press, in which case it presses once and finishes at once. Put a `wait_for` on a line that comes after the old one first when that matters. |
| `set <setting> <value>` | Sets a registered setting from its text at the runtime layer, as if changed in the settings UI (`autoplay: set name = value`); an unknown setting or a value that does not fit is a failure and the script goes on. The flow suite fakes a focus loss with `set eatlead_focus.debug_fake_focus_loss_s 1`. |
| `quit` | Closes the app (`rex::app::RequestShutdown(0)`). |

Pad buttons: `A B X Y LB RB LT RT L3 R3 START BACK UP DOWN LEFT RIGHT` (case insensitive).

At the end the log has `autoplay: finished, N failure(s)` (failed `wait_for`s and screenshots). The pad is released when
the script ends. A script with a syntax error does not run; every bad line is logged with its number. When the app
closes first (window closed, SIGINT, or a title exit) the script is stopped, even mid-wait, and the log says
`autoplay: finished, N failure(s) (stopped)`.

Useful log lines to wait for:
- `ApplyFrameRate`: the game read its settings (very early in boot).
- `eatlead: loading maps\<id>.map`: a map starts loading. `maps\ce314ea5f3f1f99e.map` is the front end (title and
  menus); any other `.map` is a level.
- Any feature's own log lines.

## How it works

- **Pad:** a filter on the game's own `XInputGetState` wrapper (0x82268C50, `eatlead_pad.cpp`) merges what the script
  holds into user 0: buttons ORed, triggers maxed, a pushed stick replaces the pad's. Other features add their own
  filters to the same chain instead of hooking the function again.
- **Keys and mouse:** sent to the SDK's input system as window events on the UI thread (`IInputSystem::OnInputEvent`),
  so whatever reads the keyboard and mouse (the SDK's mnk pad, the port's keyboard and mouse mode) sees them as real
  input. On a build with no keyboard and mouse layer they do nothing in game.
- **Screenshots:** a mid-function hook where the game's D3D Swap calls `VdSwap` (0x82276824) reads the frontbuffer's
  texture fetch constant (r4): base, size, pitch, tiling, format, endianness. The frontbuffer reaches guest memory only
  with resolve readback, so the harness sets `gpu.xenos.readback_resolve=full` for the shot (3 frames before it) and
  puts the old value back after. The image is the game's own output at its native resolution (1280x720), before the
  presenter scales it: no desktop capture, no UI overlays. It is untiled, converted (8:8:8:8 or 2:10:10:10) and saved
  as a PNG (stored, uncompressed: about 2.7 MB each). `eatlead_frame_capture.cpp`.
- **wait_for:** a log sink keeps the last 1024 lines with their sequence numbers; a wait matches lines after the
  previous wait's end. The harness's own `autoplay:` lines are never kept, so a marker cannot satisfy a wait by
  quoting it.
- The script runs on its own thread on wall-clock time and never touches guest memory; it is stopped when the title
  exits.

Tests (no SDK, no game data): `port/tests/run_unit_tests.sh` builds and runs `autoplay_script_test` (parser and runner
against a fake backend and clock) and `frame_capture_test` (fetch decode, tiled and linear reads, texel formats and
endian swaps, PNG output).

## Example: boot to a level and walk forward

`port/tests/autoplay/example.txt`, run on Dan's PC on 2026-12-07 and again on main's build 2026-12-08 (0 failures: title, main menu, the level
`maps\342be9db1b25fc10.map` loads, Matt walks forward and the camera turns right):

```
# Boot, skip to the main menu, continue the saved game and walk forward.
marker example start
# The front end (title and menus) loads: at once with eatlead.skip_intro (the default), after the
# logo movies without it.
wait_for eatlead: loading maps.ce314ea5f3f1f99e\.map 180
wait 12
screenshot title
# "Press the START button", then the autosave notice (A: Continue).
press START
wait 4
press A
wait 4
screenshot main_menu
# Main menu: Continue is the first item, then "load the saved data?" with YES selected.
press A
wait 3
press A
# Any other map is a level.
wait_for eatlead: loading maps.(?!ce314ea5f3f1f99e)[0-9a-f]+\.map 60
marker level loading
wait 40
screenshot level_start
# Walk forward for 3 s, then look right a little.
stick L 0 1 3
stick R 0.6 0 1
wait 1
screenshot walked
marker example end
quit
```

Notes from writing it: Continue asks "load the saved data?" with YES selected, so it takes a second A. The level map
starts loading within the release gap of that press, which is why `wait_for` looks back to the previous wait (below).

## Running it on Dan's PC

`D:\matt-hazard\wt-autoplay\tmp\run-autoplay.ps1`, started by the `matt-hazard-autoplay` scheduled task, reads
`request.txt` (exe, script, label, timeout, extra args), launches the game with the shipping defaults plus
`--eatlead.autoplay`, waits for it to exit (kills it after the timeout) and writes `request.done`. Runs use
`run\user-autoplay` (a copy of `run\user`) so a script that starts a new game never touches Dan's saves, and log to
`run\logs-autoplay` (screenshots in `run\logs-autoplay\autoplay\`). Take `D:\matt-hazard\tmp\pc.lock` around the run.

## Tested (2026-12-07)

- **Dan's PC (Windows, D3D12, depth-bias SDK):** the example above, 0 failures; screenshots of the logos, title, main
  menu and level are correct (8:8:8:8, no endian swap, 1280x720 tiled; the frontbuffer address is in the 0xE0000000
  view). Correction (2026-12-08): red and blue were swapped. The frontbuffer is BGRA and its fetch constant reads it
  through swizzle ZYX1 (dword 3 bits 1-12, logged with each screenshot); the decoder now applies the swizzle.
- **Linux headless** (`xvfb-run`, `--gpu.driver=null --kernel.headless=true`, as in `notes/codegen.md`): waits, pad
  presses, both `wait_for`s (boot and the front end map), key, mouse move, click, screenshot and quit; exit 0,
  0 failures. With the null GPU the screenshot is written but holds no picture.
- **Shutdown (review A1):** `port/tests/headless/autoplay_suite.sh` SIGINTs a game whose script is waiting on a
  `wait_for` with 10 minutes left; it closes within a second or two, logged as stopped. Before the fix (`Stop()` in
  `OnShutdown`) the same run had to be killed 20 s after the SIGINT.
