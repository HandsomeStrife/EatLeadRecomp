# Review: PR #45, scripts get the real update rate (fix/qte-speed-60fps, 500d0d8)

2026-12-11, independent review. Read-only on the branch. Linux Release build, headless, one game at a time under
`/tmp/eatlead-game.lock`.

**Verdict: not yet.** The hook works and its test is sound as far as it goes. But it changes all 25 uses of
`UPDATES_PER_SEC`, and 10 of them use the constant the other way round: they turn an authored **30 Hz frame count into
seconds** for a game-time timer. Those were already right at 60 fps before this PR, and the PR halves them. They are
nearly all in cover (the game's core move) and aim assist. The fix needs to apply only to the uses that count updates.

## How the 25 uses were read

No script decompiler exists in the repo, so I wrote a small one for this review (scratch only, not committed). The
`.gam` is a tree of objects: `class id, 0xBBBBBBBB, end offset, count`, children nested inside. Classes used here:
0x78 assignment, 0x6F binary op, 0x9E constant reference (the PR's gcConstant), 0x72 float literal, 0x76 if,
0x110 time in the current state, 0x117 state timer. The op code is the u32 just before a 0x6F node's first child.
I mapped them from how they are used across the whole file (literals next to each op):
0/1 and/or, 2-7 `== != < <= > >=`, 8 `+`, 9 `-`, 0xA `*`, 0xB `/`, 0xC min, 0xD max (e.g. `max(x, 0.001)`,
`x * 0.5`, `x / 2`, `angle + 180`).

0x110 and 0x117 are in **seconds of game time**: elsewhere they are set or compared with 0.5, 0.2, 0.155, 0.033 (one
30 Hz frame), `Char_RegenInitialDelay`, `Input_PeekTimeThreshold`. `MGR_GameTime`'s own comment says a StateTimer
follows the (scaled) global time, which is why it uses a frame counter instead.

## Every use, and whether 60 is right

| Offset | Script | Expression | Kind | Answer 60 at 60 fps |
|-|-|-|-|-|
| 0xD93848 | DG_HUD `Group_Damage`, Scrolling | `step = 90 / (60 * UPS)` | per-update step | right |
| 0xD93A60 | same | `step = 60 / (60 * UPS)` | per-update step | right |
| 0xEAB104 | `FX_CodeOrb` Moving | `maxSpeed = 20 / UPS`, then a per-update move | per-update step (most likely) | right |
| 0xEC10A4 | `FX_ModMaterialVar` (the suite's fade) | `cur = clamp(cur + (rate / UPS) * k, 0, max)` | per-update step | right (measured) |
| 0xFB81A0 | `CalcHealthRegenPerTick` | `perTick = (max / Char_RegenTimeToFullHealth) / UPS` | per-update step | right |
| 0xFC3CC4 | upgrade meter ("full meter should last 15 secs") | `drain = MaxCodeAccumulation / (UpgradeTimeLimit * UPS)` | per-update step | right |
| 0x1F4CAE8 | explosive, CountdownToFading | `if (frames == int(UPS) * t)` | update counter | right |
| 0x24831C0 | `MGR_GameTime` EaseIn | `steps = int(seconds * UPS)` | update counter | right |
| 0x2484B34 | `MGR_GameTime` Running | `steps = int(seconds * UPS)` | update counter | right |
| 0x2485D08 | `MGR_GameTime` EaseOut | `steps = int(seconds * UPS)` | update counter | right |
| 0x2504220 | camera Reorient | `frames = int(clamp(..., 0.1, 0.3) * UPS)` | update counter | right |
| 0x25048B8 | camera Reorient | `turnRate = angle / (frames / UPS)` | neutral (UPS cancels) | right |
| 0x2524984 | `UpdateAimAssist` | `v = rate / UPS` | per-update step | right |
| 0x2524C5C | `UpdateAimAssist` | `v = (a * int(b)) / UPS` | per-update step | right |
| 0x25C3644 | `Group_FPrompt` (boss QTE meter) | `step = size / (seconds * UPS)` | per-update step | right |
| 0x1D4227C | CoverIdle | `timeInState > 4 / UPS` | **frames to seconds** | **wrong**: 0.133 s becomes 0.067 s |
| 0x1D5009C | CoverLeanStart ("leans out faster to match camera zoom") | `stateTimer = 6 / UPS` | **frames to seconds** | **wrong**: 0.2 s becomes 0.1 s |
| 0x1D536BC | CoverLeanIdle ("blend must complete before allowing a lean stop") | `stateTimer = 5 / UPS` | **frames to seconds** | **wrong**: 0.167 s becomes 0.083 s |
| 0x1D64B68 | CoverAtEdge | `f(timeInState, 4 / UPS)` | **frames to seconds** | **wrong**: halved |
| 0x1D64DD4 | CoverAtEdge | `f(timeInState, 0 / UPS)` | frames to seconds | no effect (0) |
| 0x1D695F8 | CoverAtEdge ("10-frame delay") | `timeInState > Cover_EdgeArriveLeanDelay_frames / UPS` | **frames to seconds** | **wrong**: halved |
| 0x1DB8144 | CoverMove2m ("start timer to begin move") | `stateTimer = 6 / UPS` | **frames to seconds** | **wrong**: 0.2 s becomes 0.1 s |
| 0x1DBA8A8 | CoverMove2m ("start lerp") | `lerpTime = 19 / UPS` | **frames to seconds** | **wrong**: 0.633 s becomes 0.317 s |
| 0x2504D1C | camera Reorient | `stateTimer = (frames + 3) / UPS` | mostly neutral | the 3-frame pad halves (0.1 s to 0.05 s); minor |
| 0x2527E00 | `UpdateAimAssist` ("no aim assist if deadstick longer than the walk-to-idle blend") | `timeInState == 6 / UPS` | **frames to seconds** | **wrong**: 0.2 s becomes 0.1 s, and see R2 |

So the PR's claim "a seconds-to-updates conversion counted down per update" fits 15 uses. The other 10 are the
reverse: `frames / UPDATES_PER_SEC` gives seconds, and the timer they feed runs on game time, which the engine
already keeps right at 60. Before this PR those were exactly the console's lengths at 60 fps; with it they are half.

## Findings

**R1 (blocking): cover and aim-assist delays are halved.** The comments next to them say why they exist: "blend must
complete before allowing a lean stop", "do not allow lean until we have blended all the way into idle", "TODO: this
should be a key event on the anim". The animations follow game time. With the PR, a lean can start or stop before
its blend finishes and a cover move begins its lerp in half the time, so expect pops or snaps in cover. This is the
same class of bug as the QTE report, made new by the fix.

Fix: apply the override only where it is read as a rate. Options, best first:
1. Key on the reference, not the definition: each gcConstant reference (`self`) has its own object. Override only for
   the references in the "right" rows above (by owner path, which `ScriptPath` already gets, or by the reference's
   position in the loaded `.gam`). An allow-list of 15 is safer than a deny-list of 10: an unknown use keeps the
   console behaviour.
2. Or answer 60 everywhere and patch the 10 frame-count uses' numerators (×2) in the loaded data. More moving parts.

**R2: a float equality that the console never ran.** `UpdateAimAssist` tests `timeInState == 6 / UPS`. On the console,
and in the port without the PR, that is `0.2f` against 120 ticks of state time, the exact comparison the game shipped
with. With the PR it is `0.1f` against 60 ticks. Whether those compare equal depends on how the engine turns ticks
into seconds; if they never match, that branch (clearing the aim-assist target) never runs at 60 fps. Not tested.
Goes away with R1's fix.

**R3 (test): the suite's second check repeats its first.** The ratio it reports is
`updates / UPDATES_PER_SEC / game seconds`. Updates per game second is the frame rate (28 per 0.933 s at 30, 58 per
0.967 s at 60, exactly), so the ratio is `fps / UPDATES_PER_SEC`: it is 1.00 whenever the value returned equals the
frame rate, which the first check already asserts. It proves the value reaches the script; it does not show that any
countdown keeps time, and it cannot see R1 (no use in the suite's route is a frames-to-seconds one). The suite is
still worth keeping as the wiring check. It should say what it measures. After the R1 fix, add a check that a
frames-to-seconds reference (e.g. `CoverLeanStart`) still gets 30 at 60 fps, if any can be reached headless;
otherwise a unit check on the allow-list.

**R4 (notes): `notes/60fps.md` §9 says the cover lean delays, aim assist and camera use the constant "to count in
updates".** Ten of them don't. Fix the list with the table above.

## Things checked that are fine

- **When the rate is read vs when it can change.** `eatlead.fps` is `kRequiresRestart` (PC Settings shows it as
  applying after a restart), and `ApplyFrameRate` writes ticks/frame before any script runs: in all three runs
  `ApplyFrameRate ... ticks/frame 10` (or 20) is logged ~2 s before the first read (`MGR_GameTime.Running` at frame
  110-126). So nothing computed at 30 is later counted at 60 within one session. If the fps row ever becomes live,
  values cached at spawn (`CalcHealthRegenPerTick`, the fade rate) would be stale until recomputed.
- **ticks/frame = 0** leaves the disc's 30: fail-safe, and not reachable in practice (set before scripts run).
- **Save data.** Saves hold the map, checkpoint index and script variables in save groups (weapons, story flags,
  upgrades; notes/savestate.md); health is reset on restore. None of the 25 results is in those groups as far as the
  data shows; the per-update steps are recomputed when their states run. Low risk, not proven: a save made at 30 and
  loaded at 60 with an upgrade meter running is the case to feel.
- **Physics and networking.** None of the 25 is physics or networking; the engine's own time is tick-based.
- **Name match.** Compares the inline name with its NUL, so `UPDATES_PER_SEC_X` can't match. The hook runs on every
  constant read, but it is one handle lookup and a 16-byte compare.
- **Slow motion rounding** (PR's "not fixed" 1): agree, separate issue.

## Runs (this worktree, 500d0d8)

- Unit tests (`run_unit_tests.sh`): all passed.
- `script_rate_suite.sh`: 9/9 PASS. T: 30, 28 updates in 933 ms game, ratio 1.00. S: 60, 58 in 967 ms, 1.00.
  O: 30, 58 in 967 ms, 2.00. Same numbers as the PR.
- Mutation M1 (override line removed): S goes red (value 30, ratio 2.00), 2 failures. Restored, rebuilt, tree clean.
- `flow_suite.sh` 27/27 PASS, `skips_suite.sh` 31/31 PASS (no regressions in boot, menus, cutscenes).
- Not run: anything that reaches cover, aim assist or a boss; none can be driven headless today, so R1 is from the
  script data, not seen running.

## Feel on real hardware (after R1 is fixed; or now, to see R1)

1. Cover: take cover, lean out and back, move along cover, arrive at an edge and lean. Compare `--eatlead.fps=30` and
   60, and on this PR's build `eatlead_debug.script_rate_fix=false` vs true. With the PR as is, lean in/out and edge
   arrival should look snappier or pop at 60.
2. Aim assist: let go of the stick on a target, then move again; the snap should feel the same at 30 and 60.
3. A boss QTE at 30 vs 60 with `--eatlead_debug.log_script_rate=true`: meter fill/drain and prompt windows. Keep the
   log; it shows which references the QTE reads.
4. Melee kill slow motion length; health regen after damage; the low-health heartbeat and hit arc.
5. Upgrade meter drain (15 s when full), including after loading a save made at the other frame rate.
6. Music fades between areas.
