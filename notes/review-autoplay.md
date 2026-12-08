# Review: PR #8, feature/autoplay at 2c5de9a (2026-12-08)

**Scope:** `5d81d84` (the harness), `fdebb09` (notes) and `2c5de9a` (removing the log sink on
quit).
- **Script:** `eatlead_autoplay_script.*`, the parser and runner, with no SDK dependency.
- **Engine side:** `eatlead_autoplay.cpp`.
- **Pad filter chain:** `eatlead_pad.cpp`.
- **Frame capture:** `eatlead_frame_capture.*`.
- **Wiring:** `main.cpp`, plus the map-load log line in `eatlead_quit.cpp`.

**Method:**
- Read every changed line, and checked the SDK's exit paths (`title_app.cpp`, `title_exit.h`).
- Ran the unit tests (`run_tests.sh`: autoplay_script, frame_capture, kbm_logic and glyph_sheet,
  all pass) and 4 parser mutations.
- Fuzzed the parser under ASan and UBSan with 200,000 random scripts plus edge cases.
- **Built 2c5de9a and ran 3 exit-path scripts headless** with the null GPU driver, in this
  session's scratchpad. The generated code and the binaries were deleted afterwards.
- Dan's PC not touched.

## What I checked and found sound

### Inert when the setting is empty: yes
- `OnTitleLaunch` returns before doing anything, so no pad filter, log sink, thread or readback
  is set up.
- The swap hook's first check is `g_running`, which stays false.
- The shared pad hook (`eatlead_pad.cpp`) calls the original function and returns at once when no
  filter is registered.
- `eatlead.autoplay` is `kLockedInGame`, so nothing can turn it on mid-game.
- A script with any parse error doesn't run at all. Nothing half-runs.

### The parser can't crash
- The fuzz run (200,000 random scripts, plus empty input, comments only, CRLF, `nan`/`inf`,
  missing arguments, `((((` as a regex) found nothing under ASan and UBSan.
- A bad regex is caught (`std::regex_error`) and counted as a failed `wait_for`.
- Mutations of the negative-wait, stick-range and screenshot-name checks are killed. Screenshot
  names are limited to `[A-Za-z0-9_-]`, so a script can't write outside `logs/autoplay/`.
- `wait_for 0` survives mutation, but it only fails at once, which is harmless.

### The screenshot readback toggle restores its value (but see A3)
- `readback_resolve` is set to `full` only if it wasn't already, and set back afterwards. That
  happens on every path out of the wait: a frame arriving, the 10 s timeout, or a stop.

### The pad chain is sound
- Filters are added once at start-up (with a release store of the count) and run in order.
- The packet number is bumped per user whenever the state the game sees changes.
- A disconnected pad is only "connected" when a filter holds input.

## Findings

**A1. Medium (reproduced): a script that is still waiting blocks the shutdown.**
- **The cause:** `autoplay::Stop()`, which stops the script thread and removes the log sink, is
  only called from `OnTitleExit`.
  - The SDK raises that only when the **title** exits: main thread return, HalReturnToFirmware,
    disc error, or bug check.
  - Closing the window, SIGINT, and the script's own `quit` (`RequestShutdown`) are app
    shutdowns, not title exits, so `Stop()` never runs on them.
- **What I ran:** three scripts, headless, each stopped by SIGINT after 25 s:

  | Script | Result |
  |-|-|
  | `wait_for this-line-never-appears 600` | **did not exit for over 5 minutes** after SIGINT. Two threads were left, both in futex waits. I killed it |
  | `wait 2` then end, no `quit` | exited normally on SIGINT |
  | `wait 3`, `quit` | exit code 0 |

- So a test whose `wait_for` misses its line doesn't stop when the test runner gives up. It holds
  the game open until the wait runs out.
- That ties in with A2: a large finite timeout means it never runs out.
- I couldn't attach a debugger (`ptrace_scope` = 1), so the exact blocked call isn't known. The
  only difference between the hanging run and the clean one is a script thread still waiting at
  shutdown.
- **Fix:** call `autoplay::Stop()` from `OnShutdown`, before `TitleApp::OnShutdown`. The KBM
  branch already overrides `OnShutdown` for its own cleanup, and **has the same gap** (it merged
  this code). `Stop()` requests the jthread's stop, which wakes `Sleep`, `wait_for` and the
  screenshot wait, then removes the sink. Then re-run the `wait_for` case above: SIGINT should
  exit within a second.

**A2. Low/Medium: durations aren't capped.**
- `Number()` accepts any finite double, and `Ms()` does
  `llround(seconds * 1000)`. From the fuzz run:

  | Script line | Result |
  |-|-|
  | `wait 1e300`, `stick L 1 1 1e300` | overflow to `LLONG_MIN` ms, so they **don't wait at all** |
  | `wait_for x 1e300` | times out at once |
  | `wait_for x 1e9`, `mousemove 1 1 1e12` | effectively never end (`mousemove` loops 10^14 times) |

- They can be stopped, but A1 means nothing stops them on window close.
- **Fix:** refuse durations over, say, 3600 s in the parser, with an error per line like the other
  checks. Add a test.

**A3. Low: restoring `readback_resolve` changes the setting's layer.**
- The restore calls `SetText(name, previous)` at the **runtime** layer.
- A setting that was at its default, or set from the command line or the config file, ends up as a
  runtime-layer value with the same text. Any later `Save` writes it to `eatlead.toml`, even though
  the user never set it.
- Harmless for a throwaway test profile. But a harness run against a real user folder changes its
  config.
- **Fix:** note the layer before switching, and when it was below runtime, clear the runtime layer
  afterwards instead of setting it. (The SDK needs a "clear this layer" call; `Reset()` would drop
  the title layer too.)

**A4. Info:**
- **Regex performance:** libstdc++'s `std::regex` is recursive. A pathological pattern against a
  long log line can use a lot of stack and time, and `MatchSinceMark` re-scans every line since the
  mark on each new log line. Fine for the short patterns in the notes, but say "keep patterns
  simple" in `notes/autoplay.md`.
- **Two injection systems:** the debug `pad_script` (`eatlead_pad_inject`, used by the skips and
  flow suites) and autoplay now both inject pad input. Moving `pad_script` onto the filter chain
  later would leave one.

## Verdict: PR #8 - **merge after A1 and A2**

- It is truly inert when off, the parser holds up under fuzzing, and the readback toggle and log
  sink are handled on the script's own paths.
- **A1** is a one-line wiring fix (`Stop()` in `OnShutdown`) for a reproduced shutdown hang. It
  also applies to the KBM branch, which merged this code.
- **A2** is a parse-time cap.
- **A3** can follow.

# Re-review: PR #8, feature/autoplay at 69795b8 (2026-12-08)

**Scope:**
- `7522572`: the example script
- `afde7c8`: the A1 and A2 fixes, the change to stop during `wait_for`, `autoplay_suite.sh` and the `run_game.sh` changes
- `69795b8`: the frontbuffer swizzle

**Method:**
- Read every changed line, and the SDK's shutdown order (`App::Shutdown`, `RequestShutdown`).
- Built feature/kbm at 1156adc in my scratch clone, with the submodule SDK, at -j4. It contains all of 69795b8.
- Ran `autoplay_suite.sh` on that build, then again with the A1 fix removed.
- Ran 8 unit mutations on a scratch export.
- All builds, generated code and logs were deleted afterwards. No worktree was touched.

## The fixes close the findings

**A1: closed, and tested at runtime.**
- `OnShutdown` calls `autoplay::Stop()` before `TitleApp::OnShutdown`.
- `App::Shutdown` runs `OnShutdown` on the main thread, after the run loop. `RequestShutdown` only sets a flag. So the script's own `quit`
  never reaches `Stop()` on the script thread, where `g_thread.reset()` would join itself.
- `Stop()` can safely run twice: after a title exit, `g_thread` is already null.
- **Results:**

| Run | Result |
|-|-|
| S: SIGINT while `wait_for` waits 600 s | PASS: exit 124 after 26 s, logged "finished, 0 failure(s) (stopped)" |
| Q: `wait 3`, `quit` | PASS: exit 0 |
| S with `Stop()` removed from `OnShutdown` | **killed**: exit 137, 45 s, no "(stopped)" line. The test is real |

**A2: closed.**
- Durations over 3600 s are refused per line, for every command that takes one. 3600 itself is allowed.
- This also removes the overflow-to-no-wait case, since 3600 s is far below where `llround` overflows.

**The stop during `wait_for`:**
- When the stop ends a wait, the run now ends as stopped, not as a timeout failure that goes on to the next command.
- It returns without the final `SetPad({})`, like every other stop path. That's harmless at shutdown.

**Frontbuffer swizzle:**
- It's read from dword 3 bits 1-12: three bits per output, where 0-3 are X/Y/Z/W, 4 is 0 and 5 is 1. Values 6 and 7 are clamped to 1, and
  `Describe` prints them as 1 too.
- The order is right: R comes from bits 0-2.
- The test fetch sets `num_format` in bit 0, which proves the shift.

**`run_game.sh`:**
- `timeout -k` makes it 124 after a SIGINT and 137 when the game had to be killed. `xvfb-run` passes the child's code through.
- The 60 s default kill only shortens the hang case for the existing suites.

## Mutation log (all restored)

| # | Mutation | Result |
|-|-|-|
| U1 | no duration cap | KILLED |
| U2 | cap refuses 3600 itself | KILLED |
| U3 | stopped `wait_for` counted as a timeout | KILLED |
| U4 | stopped `wait_for` goes on to the next line | KILLED |
| U5 | swizzle ignored | KILLED |
| U6 | swizzle read from bit 0 | KILLED |
| U7 | constants 0 and 1 swapped | KILLED |
| U8 | `Read()` passes `kSwizzleRgba` instead of `fb.swizzle` | **survived** |
| R1 | `Stop()` removed from `OnShutdown` (headless S) | KILLED |

## Findings

**A5. Low: `Read()` isn't tested with a swizzled frontbuffer (U8).**
- The decoder and the texel function are each tested, but not the wiring between them.
- **Fix:** add one test that decodes a ZYXW fetch and reads a 1x1 BGRA red texel through `Read()`.

**Still open from the first review (as agreed, can follow):** A3 (the readback restore changes the setting's layer) and A4 (regex cost).

## Verdict: PR #8 at 69795b8 - **merge**
- A1 and A2 are closed. A1 was proved at runtime, both ways.
- The swizzle fix is correct.
- 8 of 9 mutations are killed. A5 can follow.
