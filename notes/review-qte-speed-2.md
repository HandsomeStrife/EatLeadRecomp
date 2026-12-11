# Re-review of PR #45 (fix/qte-speed-60fps, 5ab0c89): not yet

The allow-list design is right, and the fail-safe holds everywhere I tested it. But the fix brings in two new bugs. One misclassifies the camera's `Reorient` references, so that state lasts longer at 60 fps than on the console. The other makes the match key depend on where objects land in memory: on Windows the level-map music fade doesn't match, so the PR's 16/10 result does not reproduce on this PC.

## What I did
- **Data:** I wrote a small decoder for the `.gam` and `.map` script files (scratch only, not committed). It found the constant's reference by its hash: 25 in `Games/0000000100000001.gam` and 1 in each of the 8 level maps. I decoded the full expression around each one, plus whole functions where needed.
- **Build:** game only, against the existing SDK install (same submodule pin, f0c1a4a). Exit 0.
- **Unit tests:** all 10 C++ unit tests pass, `script_rate_logic_test` included. I compiled them directly with the VS clang because `run_unit_tests.sh` doesn't run as-is here; the two `*_test.sh` scripts were not run.
- **Mutations on the logic header:** five, and all went red:
  - an unknown key returns an allow-list entry (25 failures);
  - the rate ignores the allow-list (13);
  - the owner component-boundary check is dropped (1);
  - the expression shape is ignored (8);
  - the camera pad is added to the allow-list (3).
- **Tree:** restored and clean after every mutation.
- **Game run:** one run at 60 fps with the census and `log_script_rate` on, with all four roots of my own plus `pause_on_focus_loss=false`. It used the built-in autoplay only, so no keys or clicks were sent from outside. I held `pc.lock` and released it, and the game exited 0. The autoplay's last step (waiting for `skippable_gate`) timed out, but the boot census, the level-1 load and the level census all ran.

## Findings

**F1 (blocking): camera `Reorient` is split wrongly, so the state lasts longer at 60 fps.**

Decoded, the `MGR_Camera.Reorient` function reads:
```
L1_1 = int(remap(|angle|) * UPS)     // [x * UPS]   allowed: gets 60
turnRate = int(angle) / (L1_1 / UPS) // [x / UPS]   allowed: gets 60
stateTimer = (L1_1 + 3) / UPS        // [(+) / UPS] kept: gets 30
```
- `L1_1` is a function-local frame count and nothing counts it down per update. It only goes back into seconds.
- So the function was already right at 60 fps before PR #45: all three got 30, exactly as on the console.
- With this PR, at 60 fps the state timer becomes (2N+3)/30 = 2t + 0.1 s instead of t + 0.1 s. Since t is 0.1–0.3 s, the state runs 0.3–0.7 s instead of 0.2–0.4 s.
- If the turn rate isn't clamped at the target, the camera may also turn up to twice the angle.
- The census confirms the split at runtime: `[x * UPS] gets 60`, `[(+) / UPS] gets 30`.
- The unit test locks this in, because it lists the pad as "keep 30" and both other references as "allowed".

**Fix:** remove both `MGR_Camera.Reorient` entries from `kAllowList`, so all three keep 30 (console-exact), and update the test lists to match.

**F2 (blocking): the owner key depends on memory addresses, and MusicFade misses on Windows.**
- The Windows level-1 census shows:
  `01_JapaneseRestaurant1.MGR_MusicFade.Ready.XQ( [x * UPS] gets 30 ... census in maps\342be9db1b25fc10.map: 26 references, 15 on the allow-list, 11 keep 30`
- The PR reports 16/10 on Linux, so the suite's level-census check would fail on Windows.
- **Cause:** `ScriptPath`/`NameOf` treat any printable run of three or more bytes at +0x08 as a name. A node in the map's owner chain has what looks like a pointer at +0x08 whose bytes happen to read as "XQ(". Map objects sit in the lower heap, where pointer bytes are often printable. The `.gam` references sit at 0xF9xxxxxx (non-printable first byte), which is why they came out clean.
- The result fails safe (the reference gets 30, no crash), but MusicFade silently doesn't get the fix, and the key isn't deterministic across platforms or memory layouts.

**Fix:** accept a name only if it is a clean identifier: characters `[A-Za-z0-9_$]`, NUL-terminated inside the 0x24-byte field, with the rest of the field zero-filled as it is in the data. Better still, check the object's vtable or class. Then rerun the census on Windows and Linux.

**F3 (minor, debug only): one unchecked read in the census.**
- During the memory scan, `ConstantDefinition` reads `object+0x44` without a `Readable` check. The object comes from a handle-table entry picked by stray data that happens to match the vtable.
- That's fine if the table really has 64K entries. Otherwise it is a possible crash, but only with the census on.
- In the per-read hook, every read is either on live objects or bounds-checked.

**F4 (test):** the unit test copies its owner and shape strings from the census, so it can't catch a wrong classification (F1) or a key that doesn't build (F2). Add a check that all three `Reorient` references get the same answer. The suite's level-census check works as a cross-platform tripwire once it is run on Windows.

## The six checks
1. **Classification:** 15 of the 16 allowed references are confirmed as seconds→updates or per-update steps in the data:
   - the heartbeat steps `n/(60*UPS)` ("delta TPos per frame");
   - code orb max speed `20/UPS`, moved per update;
   - material fade;
   - regen `(max/time)/UPS`;
   - upgrade drain `Max/(Limit*UPS)`;
   - fuse `frames == int(UPS)*t`;
   - the three slow-motion `int(x*UPS)` counts;
   - the two aim-assist rates;
   - the boss prompt meter `size/(x*UPS)`;
   - MusicFade `a/(b*UPS)`, identical in all 8 maps.

   The exceptions are the two `Reorient` entries (F1). The 8 cover references and the aim-assist deadstick check really are frames→seconds conversions on state time, so 30 is right for them.
2. **Key robustness:**
   - No two references share a key while needing opposite answers.
   - Localisation can't change the key: there is one `.gam`, and the language folders hold only `.loc` string files.
   - It survives other level maps in the data (all 8 have the same shape), but not at runtime because of F2.
   - An unbuildable key falls back to 30: `?`, a failed read, or an unknown path all return null, and the MusicFade miss proved it live.
3. **Node reads:** the hook's reads of the parent node, operand array (length = 2) and operands are bounds-checked, the operand pointer is checked against wrap-around (`operands < 4`), and a null parent falls back. `Readable` checks the first and last page, which is enough for reads of 0x1000 bytes or less.
4. **Cost:** a constant read that isn't UPDATES_PER_SEC costs one handle lookup and a 16-byte compare. An UPDATES_PER_SEC read costs a mutex, a hash lookup and two loads, cached per reference, checked against owner and handle, and cleared on map change. That's cheap. (Theoretical only: if a reference's address were reused within a map with the same owner and handle, it would get a stale answer.)
5. **Census:** debug-only, off by default, as are `log_script_rate` and `script_rate_fix`. The census took 91 ms at boot and 37 ms on the level.
6. **Fail-safe mutation:** covered by the five unit mutations above, plus the live MusicFade miss on Windows, which got 30.

The branch is 6 commits behind main but merges cleanly.

## Verdict
**Not yet.** The changes needed are:
- F1: drop the two `Reorient` entries.
- F2: harden name reading in `NameOf`, then confirm the census gives 16/10 on Windows.
- F4: update the unit test to match.

After that it should be ready to merge.

## Cleanup
The scheduled task, the worktree (the `game` junction was removed first; the game data is intact), the build output, the run folder and the logs are all deleted. The lock is released. Nothing was committed or pushed.
