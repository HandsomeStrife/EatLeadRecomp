Reviewed: draft PR #43 (feat/one-settings-menu) at d1f0c06, the test fixes on top of 13ad5c2.

# Review of d1f0c06 on top of 13ad5c2 (draft PR #43)

**Verdict: merge.** I found no path where a failing game now passes a suite that was red before. Three small follow-ups are below, none blocking.

I didn't do a real game run, because there is no build of this branch on the PC. I also skipped the unit tests, since the diff touches only two test scripts and a notes file. Everything below comes from stand-in games run in WSL through Debian's real `xvfb-run` script, with a fake X server.

## 1. Run G's new wait: still proves the claim
The checks themselves are unchanged. They still need the exact values, logged between "resume" and the end of the script. The log line prints the value the hook returns to the game.

I ran the real suite against a simulated game:

| Case | Result |
|---|---|
| Correct reads 8, 24 or 110 s after resume, or invert read first | pass |
| Old suite: read at 8 s / at 20 s | pass / the same two checks fail |
| Override broken, or the game's own values used | both checks fail |
| Read never happens, happens only before resume, or comes after 120 s | both checks fail |
| Crash | both checks fail, and so does "no crash" |
| Wrong aim speed only | the aim speed check fails |
| Wrong, missing or 5 s late invert | the invert check fails |

- **What the wait covers:** it waits only for aim speed, then allows 2 s for invert. If the two reads ever drift apart, G fails wrongly; it can't pass wrongly.
- **Limit of the proof:** G shows what the hook returns, not that the camera uses it. That was already true.

## 2. `run_game.sh`: exit codes are right

| Game ends with | Recorded |
|---|---|
| Normal quit | 0 |
| Own exit code 1 or 5 | 1 or 5 |
| Timeout / had to be killed | 124 / 137 |
| SIGSEGV / SIGABRT / SIGTERM | 139 / 134 / 143 |
| Game program missing | 127 |

- **Cleanup failure:** all the codes except 127 (not tried) stay right when `xvfb-run`'s cleanup fails. The old script recorded 5 for every one of them, which also hid crashes.
- **`xvfb-run` missing or killed:** this records `xvfb-run 127` or `xvfb-run 143`, which no exact check for 0 or 124 accepts. `autoplay_suite.sh` S only checks "not 137", so that one line would still pass. The old script had the same gap, and S's log checks catch it.
- **Arguments:** spaces and shell characters reach the game unchanged.

## 3. Is the explanation sound?
- **Exit 5:** yes. Debian's script exits 5 exactly when it can't remove its temporary folder, and prints the message you found in `N/stdout.txt`. I reproduced 5 with the old script and 124 with the new one. Why the removal failed on the server is still unknown.
- **Run G:** the explanation fits the code, and a late read reproduces exactly those two failures. I didn't confirm the 8 to 24 s timings on the real game, so your Linux rerun of G is the final proof.

## Follow-ups (not blocking)
1. **`vulkan_exit_suite.sh` needs the same change.** With a failed cleanup, a clean run gives 2 false failures, and the known lavapipe abort (LP1) gives 3 failures instead of KNOWN. It can't pass wrongly.
2. **Cleanup failures are now quiet, and each one leaves an Xvfb running.** Debian's script exits before it stops the server. The only trace is the message in `stdout.txt`. I'd have `run_game.sh` print a warning when `xvfb-run` returns non-zero. It's also worth checking the server for leftover Xvfb processes.
3. **The "No code: the game never started (no X server)" comment is wrong.** With `-a`, if Xvfb fails all 10 tries, Debian's script runs the game anyway, with no display. The old script recorded 1 there for a game that exited 0; the new one records the game's own 0. The suites' log checks still apply, but a missing X server is no longer flagged. The warning in item 2 would cover this too.

## Clean-up
I removed my test folder and stopped my stand-in processes. I made no commits or pushes, launched no game and took no slot lock. WSL's `/tmp` has six `xvfb-run.*` folders from 15:43 to 15:44, before I started. They aren't mine, so I left them.
