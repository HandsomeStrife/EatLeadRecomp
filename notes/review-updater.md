# Security review: the updater on feature/installer (2026-12-07)

**Scope:**
- **Commit reviewed:** the committed tip `af37134`. The updater landed in `ad66d7a` and
  `a36fa8b`, with small follow-ups in `f25463e` and `012315c`.
- **Files:**
  - `port/launcher/updater/` (`minisign`, `update_manifest`, `feed`, `semver`, `updater`)
  - `ui/update_flow.cpp`, `ui/update_dialog.cpp`
  - the startup order in `ui/launcher.cpp`
  - the signing steps in `release/release.ps1`
- **Design:** `notes/installer.md` §5.
- **Method:**
  - Read every line of the updater.
  - Built a `git archive` export in this session's scratchpad (`upd/`) with clang-20; 61/61
    tests pass. The installer worktree was not touched.
  - Ran 14 mutations and one power-loss probe, all reverted (the log is at the end).
- **Not tested:** the WinHTTP path is Windows-only. Linux and the tests use `file://`, and I did not
  run anything on Dan's PC. Everything about TLS below comes from reading the code.

## Summary

**The trust chain is sound, and its main links have tests.** A pinned Ed25519 key signs
`update.toml`, and the signature is checked over the exact bytes that are then parsed. The signed
TOML pins the zip's SHA-256 and every file's SHA-256. The hashes are checked on the bytes as they
are written to staging. Downgrades are refused, TLS fails closed, and a build without a key refuses
every update.

**The weak point is crash safety, not cryptography.** A power cut in the middle of a file's swap
can leave the game with no exe, or with a mix of versions, and the recovery then reports "undone"
(V1).

## What I checked and found sound

### Key pinning
- The public key is compiled in from `release/minisign.pub` (`updater.cpp:31`, `ReleaseKey()`).
  No setting, file or flag can replace it.
- If the key is missing or doesn't parse, the build gets an all-zero key, and
  `CheckForUpdate` refuses with "this build has no release key" (`updater.cpp:197`). That fails
  closed. Mutation U6 (removing the guard) is killed.
- **Note:** `release/minisign.pub` is not committed yet, so no build can update today.
  `release.ps1:81` refuses to build a release without it.

### The signature scheme
- `minisign.cpp` follows the minisign format:
  - It checks the key ID.
  - It checks the Ed25519 signature over BLAKE2b-512 of the message (`ED` mode), or over the raw
    message for the legacy `Ed` mode.
  - It checks the global signature over `sig ‖ trusted comment`.
- Both signature checks are made with Monocypher's `crypto_ed25519_check`.
- `minisign_matches_the_real_tool` checks against vectors from the real minisign tool.
- U1, U2, U3, U5 and U14 are all killed.

### The exact bytes are verified
- **The manifest:** the signature is checked over `manifest_text`, and only then is that same
  buffer parsed (`updater.cpp:203-208`). It is not re-read from disk.
- **The package:** the signed TOML pins its SHA-256 and size. The download is capped at
  `package_size` during transfer (`feed.cpp`), then hashed (`updater.cpp:240`).
- **Each file:**
  - Its SHA-256 and size are checked on the bytes passed to the writer
    (`updater.cpp:284-296`), which are the same bytes that land in staging.
  - Zip entries that aren't listed in the manifest are never extracted.
  - The output path is `staged / <manifest path>`. A manifest path must pass
    `IsAllowedUpdatePath`, so a zip-slip through entry names isn't possible.

### Downgrade and replay
- `version <= current` is refused (`updater.cpp:210`), so an old signed `update.toml` can't be
  replayed. U9 is killed.
- A prerelease is only accepted when the build follows the beta channel. U10 is killed.
- `min_from` is enforced.
- Rollback is local only: no server ever offers an older version.

### TLS
- `HttpsGet` refuses anything that isn't `https://`.
- It uses `WINHTTP_FLAG_SECURE` with no `SECURITY_FLAG_IGNORE_*` flags. Certificate failures are
  therefore errors, and an error means no update.
- Redirects from https down to http are disallowed.
- A status other than 200 (including 0, when the header query fails) is an error.
- Because every byte is pinned by the signature, TLS only adds privacy and availability here, not
  integrity.

### Parsing release metadata
- toml++ runs with exceptions off. Sizes are bounded: 4 MB for the manifest, 8 KB for the
  signature, 1 GB per file, and at most 4,096 files.
- Paths are refused if they contain `\` or `:`, start with `/`, have an empty part, `.` or `..`, a
  trailing dot or space, or a control character. Duplicate paths are refused too.
- The protected folders (`game/`, `user/`, `mods/`, `cache/`, `logs/`, `updates/`, `.update/`) and
  the protected files (`eatlead.toml`, `install.toml`, `portable.txt`) are refused. U11 is killed.
- The package URL must be either a bare name next to `update.toml`, or `https://github.com/…`.
  U13 is killed.
- Journal paths are checked again on load. U12 is killed.
- **Release notes** are drawn with `TextWrapped("%s", …)`, so there is no format-string bug.

### The opt-out
- `StartBackgroundCheck` returns at once when `check_on_startup` is false (`update_flow.cpp:230`).
- The only other network call is the re-fetch after the player clicks **Update** on an offer.
- The background check starts only after `LaunchTitle`. That is after the wizard, whose tick box
  sets the opt-out, so a first-time player can opt out before any request is made.
- Dev mode skips the updater entirely.
- One gap remains: V3.

### Other checks
- **Thread safety:** the update dialog's state is changed from the worker thread under `mutex_`.

## Findings

**V1. Medium: a power cut inside a file's swap breaks the install, and the recovery reports
"undone".**
- **Where:** `updater.cpp:349-361`. For each file, `ApplyStaged` does three things:
  1. `Move(target → backup)`
  2. `Move(staged → target)`
  3. only then, `SaveJournal` with that step.
- On the next start, `FinishPending` undoes only the steps that were journaled.
- **What I ran:** a probe in the scratch export (since removed) that recreates the on-disk state
  after the power goes:
  - **After move 1:** `eatlead.exe` is missing. The old exe is in `.update/backup/`.
    `FinishPending` returns `kRecovered`, and the exe is still missing.
    - In real life the launcher can't even start to recover, because it *is* `eatlead.exe`. The
      player has to reinstall.
  - **After move 2:** `eatlead.exe` is 0.2.0 while every other file is 0.1.0. `FinishPending`
    returns `kRecovered`, and the dialog says "It was undone, so you're still on 0.1.0".
    - The journal is now `rolled_back`, so no rollback is ever offered for this mix.
- **The window:** two renames plus a journal write that is fsynced and renamed, for every file. It
  is small, but every update passes through it, and the exe is the first file in the list.
- **Fix: write-ahead.**
  1. Record the step ("replace X", "add X") in the journal, and sync it, *before* moving anything.
  2. Make `Undo` idempotent for each step:
     - if the target is missing and the backup exists, move the backup back;
     - if the backup is missing, leave the target alone (today `Discard` runs first, and the file
       would be lost);
     - if the target is missing for an `add`, do nothing.
  3. Add tests that cut power after each of the two moves, like the probe above.

**V2. Low: the package checksum survives mutation (test gap).**
- **Where:** `updater.cpp:240`. Removing the `*hash != manifest.package_sha256` comparison (U7)
  leaves every test green.
- `update_refuses_a_modified_package_even_if_its_files_match` adds an extra file, so the size check
  catches it before the hash matters.
- **Why the hash matters:** the per-file hashes would still stop a bad exe. But the package hash is
  what keeps attacker-controlled bytes away from miniz's zip parser, which is a C parser of
  untrusted input. Without it, an attacker who can serve a same-size zip reaches that parser.
- **Fix:** add a test that swaps in a different zip of exactly `package_size` bytes. For example,
  flip one byte in a stored entry's local header or comment.

**V3. Low: after opting out, a cached offer is still shown.**
- **Where:** `update_flow.cpp:167`. `RunStartupUpdates` offers `check.toml`'s cached result
  whatever `check_on_startup` is set to.
- **Scenario:**
  1. A check finds 0.4.0.
  2. The player turns updates off.
  3. On every start they are still asked "Update to 0.4.0?".
  4. Clicking **Update** contacts GitHub. That is the player's own action, so it isn't a privacy
     breach, but it does contradict the setting they chose.
- **Fix:** skip the cached offer when `check_on_startup` is false. Alternatively, delete
  `check.toml` when the setting is turned off.

**V4. Low: closing the window during an update hangs and then restarts the game.**
- **Where:** `update_flow.cpp:184-205`. When the window closes, `Wait` returns `kLater`.
  - `worker.join()` then blocks until the download and the swap finish, because the progress
    callback always returns `true`, so nothing ever cancels.
  - After that, `Restart(args)` launches the game that the player just closed.
- **Scenario:** the player closes the window and sees nothing. If they then kill the process from
  Task Manager, they land in V1's window.
- **Fix:** keep a `cancel` flag set when `Wait` returns `kLater`, and have the progress callback
  check it. Abort before `ApplyStaged` once the flag is set. Only restart when the dialog is still
  open.

**V5. Low: the staged files are re-checked by size only before the swap.**
- **Where:** `updater.cpp:320`.
- Staging and swapping run back to back on one worker. Changing a staged file in between would need
  write access to the program folder, and that already allows replacing the exe directly.
- **Fix, as defence in depth:** re-hash each staged file inside the swap loop, just before
  `Move(source, target)`. It costs a few hundred milliseconds.

**V6. Info: an unparsable `EATLEAD_VERSION` turns off downgrade protection.**
- **Where:** `semver.cpp`, `CurrentVersion()`. A version string that doesn't parse silently falls
  back to `0.0.0`. Any signed release is then "newer", so an older signed manifest would be
  accepted.
- **Fix:** have CMake fail the build when `EATLEAD_VERSION` doesn't parse, or refuse update checks
  when the version is `0.0.0`.

**V7. Info: the path filter is defence in depth only.** These are worth tightening, because a
release-script mistake, not an attacker, is the realistic way in:
- **8.3 short names:** `GAME~1/default.xex` passes `IsAllowedUpdatePath`. On a volume with 8.3
  names it resolves into `game/`. Refuse `~` followed by a digit in any path part.
- **Windows device names** (`con`, `nul.dll`) are not refused. Reuse `IsSafeName` from
  `core/safe_path.h`.

**V8. Info: the design notes and the code disagree.** `notes/installer.md` §5 needs updating:

| Design says | Code does |
|-|-|
| `update.json` | `update.toml` |
| SHA-256 with BCrypt | an in-tree SHA-256 |
| resume with HTTP Range | the download restarts from zero |
| downloads `Setup.exe` with UAC when the folder isn't writable | opens the releases page |
| allows `objects.githubusercontent.com` | the URL must be on `github.com`; the CDN is reached by redirect |

- The trusted comment (`EatLeadRecomp <ver> <file>`) is signed but never compared to the
  manifest. That's acceptable, because the version check uses the signed TOML itself.
- **Healthy after 60 seconds:** the 60 seconds count from `LaunchTitle`, so a version that crashes
  at the first level after that is marked healthy. The manual rollback still works.

## Verdict: **safe to merge, but fix V1 before the first signed release**

- **No signature bypass found.**
  - Every signature mutation is killed (U1 to U6, U14).
  - So are the downgrade, prerelease, path and journal guards.
  - Nothing outside the signed manifest decides what gets executed.
- **Merging now is safe** because the updater is inert until `release/minisign.pub` is committed.
- **Before a real key ships:**
  - V1 (the write-ahead journal, plus tests for a power cut after each move).
  - V2's test.
  - V3 and V4 are small, and worth doing in the same pass.
- After those fixes, the updater needs its own re-review. Rewriting the swap journal is exactly
  the kind of fix that introduces new bugs.

## Mutation log (all restored, scratch export only)

| # | Mutation | Result |
|-|-|-|
| U1 | Ed25519 file signature result ignored | KILLED (3 tests) |
| U2 | trusted-comment signature ignored | KILLED |
| U3 | key ID not compared | KILLED |
| U4 | `CheckForUpdate` ignores a failed verify | KILLED |
| U5 | prehash over an empty message | KILLED |
| U6 | zero-key ("no release key") guard removed | KILLED |
| U7 | package SHA-256 not compared | **SURVIVED** (V2) |
| U8 | per-file SHA-256 not compared | KILLED |
| U9 | downgrade allowed | KILLED |
| U10 | prerelease offered on stable | KILLED |
| U11 | protected folders writable | KILLED |
| U12 | journal paths not checked | KILLED |
| U13 | package URL host not restricted | KILLED |
| U14 | legacy `Ed` treated as prehashed | KILLED |
| probe | power cut after one or both moves of a file's swap | **reproduces V1** |

- **Scripts:** `mut_upd.py` in this session's scratchpad. The probe test was added to the scratch
  copy of `tests/test_updater.cpp` and removed afterwards (checked with `cmp` against `af37134`).
