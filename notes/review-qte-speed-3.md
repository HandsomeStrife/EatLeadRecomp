# Third review of PR #45 (`fix/qte-speed-60fps`, 9e7693f): merge

**Verdict: merge.** I found no blocking problems in 9e7693f. The second review's F1–F4 are fixed, and the fixes add no new bug. This was read-only: nothing was committed or pushed, and the tree was clean when I removed it.

## What I did
- **Build:** game only, skipping the SDK step (configured against the existing SDK install, same submodule pin `f0c1a4a`). Exit 0.
- **Unit tests:** all 10 C++ unit tests pass, `script_rate_logic_test` included (0 failures). The `*_test.sh` scripts were not run.
- **Mutations:** three mutations of `CleanName` on a scratch copy, outside the tree. All three went red:
  - no zero-fill check: 6 failures;
  - `(` accepted as a name character: 1;
  - a name filling the whole field allowed: 2.
- **Disc decode:** I wrote my own scratch decoder for the `.gam` and all 10 `.map` files (not committed). It resolves:
  - the node tree;
  - the binary and assignment operators;
  - constant, struct and member names, from their hashes and member ids;
  - comments.
- **Game run on Windows:** level 1 at 60 fps, with the census and `log_script_rate` on.
  - All four roots were my own, plus `pause_on_focus_loss=false`.
  - I held `pc.lock`, waiting first while another worker's game finished.
  - Input came from the built-in autoplay only; nothing was sent from outside the game. The game exited 0.

## Findings

**1. Could `CleanName` reject a real owner name? No, so no reference loses its fix.**
- Every name on the owner chains of all 26 references passes, in the `.gam` and in all 8 level maps. That includes level prefixes that start with a digit (`01_JapaneseRestaurant1` … `08_OfficeBuilding`) and mixed case like `Mgr_Music` and `PROTO_MGR_DEBUG`.
- Across all 25,202 name records in the data, only 54 distinct names would be rejected. They are all facial-rig bones (`Facial_Rig_Brow-L-…`, with hyphens) or UI sprites (`UI Sprite399`, with spaces). None is a script owner.
- The longest names are cut to 35 characters plus a NUL, so the case of a full 36-byte name never happens.
- In the data, every name field is zero-filled after the NUL, which is what the check requires.

**2. The 14 allowed references, read from the disc:** all are seconds→updates.

| Reference | Decoded |
|-|-|
| Heartbeat ×2 | `step = 90 or 60 / (60*UPS)`, then `TPos = fmod(TPos + step, 1)`; the comment says "T/frame" |
| Code orb | `maxSpeed = 20/UPS`, then a move per update |
| Material fade | `_CurTime = clamp(_CurTime + (x/UPS)*k, …)` |
| Health regen | `(MaxHealth / Char_RegenTimeToFullHealth) / UPS`, per tick |
| Upgrade meter | `CodeAccumulated -= Max / (UpgradeTimeLimit*UPS)`; "Full meter should last 15 secs" |
| Slow motion ×3 | `NumUpdatesLeft = int(EaseInTime / Duration / EaseOutTime * UPS)` |
| Aim assist ×2 | `VelocityXY = x/UPS`, `VelocityYZ = (a*b)/UPS`, compared with the target's motion per update |
| Boss meter | `FinalAdrenMaxWidth / (TimeForFinalPrompt*UPS)` |
| Music fade, all 8 maps | `dVolume = a / (b*UPS)` |

- **Explosive fuse:** the notes call it `int(UPS)`, but the unary operator there is negation. I confirmed that from other uses: `IsFacingRight ? -x : x`, `-0.5*(…)` and `CountUpToDeath = -MaxLifetime`. So the expression is `if (health == -UPS*FuseTimer) fade; health -= 1` every update. It is still seconds→updates and still right to allow. Only the notes' and test's wording ("int(UPS)") is wrong.
- **Aim assist:** I'm only moderately confident about these two. The input's source is an engine node I couldn't name. But the value is compared with a per-update target delta, so per update is the consistent reading.
- **Camera `Reorient`:** its local frame count `L` is used only in `turnRate = angle/(L/UPS)` and `stateTimer = (L+3)/UPS`. Keeping 30 for all three references is right, which confirms the F1 fix.
- **The 12 that keep 30** (cover, the deadstick check, Reorient) all decode as frames→seconds.

**3. Do the census and the per-read hook agree? Yes.**
- Both call the same `Identify`. The `Readable` checks added to the census and to `Operand` only stop reads of stray memory that the hook never makes.
- On this PC:
  - boot census: **25 references, 13 allowed, 12 keep 30**;
  - level 1 census: **26, 14, 12**;
  - no `[?]` and no stray path components.
- Live reads matched the census: `MGR_GameTime.Running` 60, `FX_ModMaterialVar` 60, `01_JapaneseRestaurant1.MGR_MusicFade.Ready` 60.

**4. Small leftover risk (not blocking).** A junk field still passes `CleanName` if it happens to be three or more identifier bytes, then a NUL, then 32 zero bytes. Then the reference fails safe to 30. The odds are low, and they depend on how memory is laid out, so the census in other maps is the place to watch. Checking the object's class would close it, but no single class for named objects is known.

**5. Nits:**
- The `int(UPS)` wording for the fuse, as above.
- On Windows the autoplay's last step (`wait_for skippable_gate`) times out again, so the suite's "reached every step" check would fail there.

## Not done
- **No census in a second level.** From a fresh profile, Select Map only offers chapter 1, and Dan's saves are off-limits. Instead, levels 2–8 are covered by the disc decode above: every owner name is clean and every map has the same `dVolume` shape. Runtime heap layout in other maps is untested.
- The Linux suites are left for the manager to run.

## Cleanup
The scheduled task, run folder, `game` junction (the game data is intact) and worktree `wt-rv-qte3` are all removed. The lock is released. The scratch decoder is in the job's temp folder, which is cleared when the job is deleted.
