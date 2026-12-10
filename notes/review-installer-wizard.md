# Review: draft PR #32 fix/wizard-windowed at 4a83330 (2026-12-10)

**Scope:** 12 commits on 820b175. They cover:
- the windowed launcher screens and drag-drop
- the 360-disc-in-a-PC-drive message
- small-file progress, and the resume journal flushed every 2 s
- honest time estimates
- the opt-in ".iso to the Recycle Bin" delete
- PLAYTEST's line about a quiet uninstall

**Method:**
- Read the PR body, notes/installer.md (the last two sections), and the diff:
  - `iso_cleanup.*`, `install_job.cpp`, `wizard_model.*` and `optical_disc.*`
  - `launcher_window.*`, the `launcher.cpp` wiring and the wizard's Done and Welcome pages
- Read the SDK's `SettingsRegistry::Save` (sdk-main2 306e250) for the window half.
- Built the launcher standalone in my own worktree (`rv-wizard-windowed`, clang-20, Release, -j4): **181 tests, 0 failures**.
- 30 mutations on a scratch copy, all restored.
- On Dan's PC, under `pc.lock` (taken and released by exit code):
  - built main (820b175) and the PR from `git archive` zips, in their own folders;
  - mounted Dan's .iso read-only and unmounted it;
  - read the Recycle Bin limits.
- Afterwards I removed everything I put on the PC. The image's last-write time is unchanged, it isn't mounted, and the game was never
  launched.

## (a) Deleting the image: no path deletes it while it's needed, or for good without asking

**When it's offered** (`DeleteIsoOffer`, checked again inside `Finish`):
- Only on Done, and only for a copy (`choice_ == kCopy`) from an image identified at probe time.
- Only when every file checked out in this run: the job is done, not resumed, nothing accepted as damaged, nothing mismatched or missing,
  and more than 0 files.
- A verify run returns from `Finish` before any of this.

**Order once ticked, then Play:**
1. The install record is saved. It is written with `WriteFileAtomic`, which syncs.
2. The image is closed (`probe_->source.reset()`).
3. On a worker thread, every installed file is flushed. A failure keeps the image and is worded as a drive problem.
4. `WhyNotSameIso` checks the path, size, last-write time, and that it opens as an image with the same root directory hash.
5. Only then `recycle`.

**When does a permanent delete happen?** Only through `AnswerPermanentDelete(true)`:
- That is reached only from `kAskPermanent`, which comes only from `kNotRecyclable`.
- `RecycleWithShell` returns `kNotRecyclable` only *before* touching anything.
- The re-check runs again before the permanent delete.
- "Keep it" is the big default button. The danger button and the checkbox both need a click on the item itself, under the strict
  missed-click rule for destructive items.
- Nothing else calls `remove`.

**Is anything still using the image afterwards?**
- In copy mode, the game, the shader preparation and the updates work from `record_->game_path`.
- The wizard's next start only uses `existing->source` as the picker's starting folder.

**The Recycle Bin size check is right, as far as can be shown without a test file near the limit.**
- **Units and keys:** `MaxCapacity` is in MB (`<< 20`), read from the per-volume `BitBucket\Volume\{GUID}` key of the volume that
  really holds the file (`GetFinalPathNameByHandleW`, `VOLUME_NAME_GUID`).
- **Unknown means ask:** a missing key, `NukeOnDelete`, an Explorer policy, a drive that isn't fixed, or an unreadable size all mean
  "ask".
- **Dan's PC:** D: (the .iso's volume, `{465a8a3e…}`) allows 49,741 MB, and the .iso is 7,835,492,352 bytes, so it would be recycled.
  C: allows 97,386 MB.
- **Not verified:** the exact boundary (`<=` against Windows' own rule). The author's PC test was 1 MB against 4 TB. A 1-byte
  difference doesn't matter in practice.
- **Windows makes room:** a file that fits the bin's limit but not its free room makes Windows silently empty the *oldest* items in
  the bin. That's Explorer's normal behaviour, not a delete of the image, but the player's older recycled files can go for good. If
  you want, add one clause to the checkbox's help text.
- **The last-line flag:** `FOF_WANTNUKEWARNING` runs with no owner window and `FOF_SILENT | FOF_NOERRORUI`, so whether its prompt
  could even show is unknown. The pre-check is what matters, and it is right.

## (b) The resume journal flushed every 2 s: a crash still resumes correctly

**The order hasn't changed:**
1. The file is written as `.partial`, hashed on the way.
2. It is renamed into place.
3. Only then is its `D`/`M` line written.

**Flushing:**
- Only the flush interval changed: every 2 s or 256 MB, instead of every 50 files or 256 MB. There is still a final `Sync` at the end.
- A crash loses at most about 2 s of lines (the fflush'd user buffer or the OS cache), and those files are copied again.
- On resume, a `D` file is trusted only if it exists at its full size.

**What could be marked done but not be on disk?**
- Only after a power cut: a file whose rename and size reached the disk but whose data didn't.
- That's older than this PR. The 50-file rule had the same order and never flushed the data either.
- It can't reach the delete: a resumed copy is never offered it, and the delete path flushes every file first.

## (c) The window restore follows the player's settings and writes nothing

**`OpenWindowed`** sets `ui.fullscreen = false` at the *title* layer, and only when nothing above it (file, command line, runtime) holds
the setting.

**`SaveSettings()`** (run after the wizard, before `Restore`):
- The SDK's `Save` *removes* any entry whose effective layer is default or title.
- That is only the case when the file didn't hold the setting, so nothing is written.

**`Restore`:**
1. Resets the title layer.
2. Reads the effective value.
3. Puts back the player's own windowed rectangle (only captured when they started windowed and not maximised), or maximises.
4. Calls `SDL_SetWindowFullscreen(effective)`.

The other two screens (update prompt, shader preparation) don't touch settings at all, and every early exit is a shutdown. This matches
what the author checked on the PC: nothing written to `eatlead.toml`, and Play hands over to 1920x1080.

## (d) The disc detector: never blocks, but misfires on a mounted .iso

**It never blocks the ISO path.**
- It is a warning on Welcome only.
- "Use this file", "Find my game file...", drag and drop, the folder option and the typed path are all still drawn below it.
- USB sticks are `DRIVE_REMOVABLE` and skipped, and a film DVD is over 1 GB.

**The misfire is real, and on the most likely path: see W1.**

## Mutation log (scratch copy of `port/launcher`; the baseline fails only the release-key test, because the copy has no `release/`)

| # | Mutation | Result |
|-|-|-|
| D1 | offered after a resumed copy | KILLED |
| D2 / D4 / D5 | offered after accepted damage / with mismatched / with missing files (each alone) | survived: each is covered by the others |
| D2+D4+D5 | all three together | KILLED |
| D3 | offered for any choice | KILLED |
| D6 | offered while verifying | survived: equivalent (a verify run returns before the delete) |
| D3+D6 | together | KILLED |
| D7 | offered with 0 files | survived: equivalent in practice (no install has 0 files) |
| D8 | `Finish` doesn't re-check the offer | KILLED (2) |
| D9 | no flush before recycling | KILLED |
| D10 | no same-file check before recycling | KILLED |
| D11 | no re-check before the permanent delete | KILLED |
| D12 | "not recyclable" deletes for good without asking | KILLED (2) |
| D13 | `AnswerPermanentDelete` without its state check | **survived** (W3) |
| D14 | "Keep it" deletes | KILLED |
| I1 | size not compared | **survived** (W3) |
| I2 | last-write time not compared | KILLED (2) |
| I3 | root hash not compared | KILLED |
| I4 | an empty identity passes | **survived** (W3) |
| I5 | bin boundary `<` | KILLED |
| I6 | `NukeOnDelete` ignored | KILLED |
| I7 | unknown bin settings count as room | KILLED |
| J1 | flush errors ignored | KILLED |
| O1-O4 | detector: any size / unknown size counts / no `default.xex` check / no `VIDEO_TS` needed | all KILLED |

The window clamp and the time-left estimator already have the author's mutation list. I didn't repeat them.

## Windows: the two tests said to "fail the same way on main"

Built natively on Dan's PC (VS 18, clang-cl, Release), from `git archive` zips of 820b175 and 4a83330:

| | tests | failures | exit |
|-|-|-|-|
| main 820b175 | 139 | 1: `shader_audit_refuses_microcode_and_bad_lists` | 1 |
| PR 4a83330 | 181 | 1: the same test, same line (test_shader_lists.cpp:262) | 1 |

**`shader_audit_refuses_microcode_and_bad_lists` fails the same on both, as claimed. Why:**
- `AuditShippedShaders` builds its relative paths with `PathToUtf8(lexically_relative(stage))`, so on Windows the problem reads
  `data\cache.bin: shader microcode`.
- The test looks for `data/cache.bin`. The microcode *is* found; only the separator in the message differs. The `.xsh` and
  `helper.dll` checks have no folder in the path, so they pass.
- **Fix:** `generic_string()` for the relative path (stable, readable output for release.ps1 too), or match either separator in the
  test.

**`minisign_matches_the_real_tool` passes on both of mine, so it only fails in the author's tree. Why:**
- Dan's PC has `core.autocrlf=true`.
- In the author's PR tree (`D:\matt-hazard\wt-wizwin`), and in `wt-release`, `tests/vectors/minisign/message.txt` is 79 bytes with 2
  CRs, against the 77-byte LF original. The signature is over the LF bytes.
- My zips keep LF. So it is a checkout artifact, not code, and the same on main and the PR.
- **Fix:** a `.gitattributes` with `port/launcher/tests/vectors/** -text` (or `binary`).
- This also matters for release dry runs from a git checkout on the PC: `wt-release` has the CRLF copy.

## Findings

**W1. Medium: an .iso the player has mounted is reported as "an Xbox 360 game disc. A PC can't read it."**
- On Windows 10 and 11, double-clicking an .iso mounts it as a virtual DVD drive. Players trying to "open" their game file will do
  exactly this.
- **Dan's real image, mounted read-only:** drive E:, `DriveType` CDRom, 5,576,704 bytes, label `XGD2DVD_NTSC`, `VIDEO_TS` and
  `AUDIO_TS` at the root, no `default.xex`.
- That matches the detector's signature exactly, and the mount raises `DBT_DEVICEARRIVAL`. So the warning appears right as they do it,
  and tells someone holding the .iso that they need an .iso.
- It doesn't block anything, but it's wrong advice on the first page.
- **Fix:**
  - Recognise file-backed virtual drives. `IOCTL_STORAGE_QUERY_PROPERTY` gives `BusType == BusTypeFileBackedVirtual`, or use the
    virtual-disk API for the backing file.
  - Either skip them, or better: "Your game file is open as drive E:. That's fine. Choose the .iso file itself, or drop it here", and
    offer its path.
  - Add a classifier input for it, with a unit test.
- **Not checked:** whether picking the .iso while it's still mounted installs. Reading should work, since the mount shares read. A
  ticked delete would then fail as "in use", which the wizard already reports correctly.

**W2. Low: a real small DVD-Video (a home video, a DVD single, a mini-DVD) of 1 GB or less in a PC drive gets the same message.**
- The label is a usable extra signal: Dan's disc image is `XGD2DVD_NTSC`, which is at least one data point.
- Otherwise, soften the headline: "If this is your Xbox 360 game disc, a PC can't read it."

**W3. Low (tests): three fail-safe guards survive mutation on their own.**
- **D13:** `AnswerPermanentDelete` called outside `kAskPermanent`. Unreachable from the UI today, but it is the guard between a stray
  call and a permanent delete.
- **I1:** size not compared. Last-write time and the root hash cover it, but a same-time, same-root image of a different size wouldn't
  be caught.
- **I4:** an identity with no path or root hash passes.
- Three short tests:
  - `AnswerPermanentDelete(true)` in `kNone`, after `kRecycled`, and in `kFailed` removes nothing;
  - a file truncated or extended with its time restored is refused;
  - a default `IsoIdentity` is refused.

**W4. Info:** the Windows failures above are older than this PR, and both are environmental or textual. The `.gitattributes` and the
separator fix are worth doing before the next release dry run on the PC.

**W5. Info:** the bin can silently make room by dropping the player's oldest recycled items (see (a)).

**W6. Nit (Linux only):**
- Every delete goes to "Delete it for good?", worded as "too big, or on a USB or network drive".
- `fsync` on each file doesn't make the renames durable without an `fsync` of the directory.
- The playtest is Windows only. Word it neutrally, or don't offer the delete off Windows.

## Verdict: PR #32 at 4a83330 - **not yet**
- The parts that can lose data are sound: no path deletes the image while the install needs it, and none deletes it for good without
  the player's explicit yes. The bin pre-check follows the right rule, and the journal change is safe.
- The window hand-back writes nothing and follows the player's settings.
- W1 should be fixed first. The new disc message gives wrong advice on the most likely way a Windows player "opens" their .iso, on the
  setup's first page, which is the page this PR is meant to make clearer.
- W2 and W3 are small, and can go with W1 or follow.

# Re-review: PR #32 fix/wizard-windowed at 733082e (from 4a83330)

**Verdict: merge.** W1, W2, W3 and W6 are fixed as described. The fixes don't break the normal path: the disc message
still never blocks, and "Use this file" is the same call as a picked or dropped file. What's left is low or a nit (R1-R4).

**What I ran**
- Linux: the launcher tests (185, 0 failures) and the full game build (`linux-amd64-release`, exit 0, no warnings in the
  changed files).
- Dan's PC, under pc.lock, no game launched: 733082e's launcher tests built with clang-cl, 186 tests. The only failure is
  `shader_audit_refuses_microcode_and_bad_lists`, the same separator failure as main (W4).
- A reviewer-only probe test, added in a scratch copy and never in the branch, called `ScanOpticalDrives()` for real:
  - Nothing mounted: no volumes, nothing to explain.
  - Dan's .iso mounted read-only: `E:\`, label `XGD2DVD_NTSC`, 5,576,704 bytes, VIDEO_TS, no xex, `file_backed=1`,
    backing file `D:\matt-hazard\iso\Eat Lead (USA, Europe).iso`, `kMountedImage`. Headline: "Your game file is open as
    drive E:. That's fine." `IdentifyIso` on the backing file succeeded while it was mounted (7,835,492,352 bytes, root
    stamp read).
  - Afterwards the image was unmounted, its write time unchanged, and the scratch files removed. Elevated SSH session
    only; I didn't repeat the author's normal-user run.

**The fixes themselves**
- **Mounted-image path.**
  - `ReadMount` opens `\\.\E:` with no access rights and only asks the driver questions.
  - Every failure leaves `file_backed=false` or no backing file. The worst case is the old "if the disc..." message, or
    the mounted message with no button.
  - A mounted image is still only a candidate with VIDEO_TS, 0 < size <= 1 GB and no `default.xex`. A mounted film or
    installer, or anything big, stays `kNone` (tested).
- **"Use this file".** It calls `model_.PickSource(backing_file)`, the same entry point the file dialog
  (wizard_dialog.cpp:238) and drag-and-drop (:156) use.
  - So it goes through `ProbeSource` and every image check a picked file gets. `PickSource` only acts on Welcome or
    Resume.
  - A non-game or wrong-game image is refused by the probe, as if it had been picked (see R1).
  - The button is hidden when the search already found that same file.
- **It can't block.** `DrawWelcome` draws the warning, the optional button, then "Find my game file...", the drop hint
  and the rest as before. There's no early return and no state change unless the player clicks.
- **W2.** "The disc ... is an Xbox 360 game disc" only for a label starting with `XGD` (any case); otherwise "If the disc
  in drive E: is your Xbox 360 game disc, a PC can't read it."
- **W3.** All three author claims check out:
  - D13 is now killed (`iso_delete_for_good_only_answers_its_own_question`).
  - I1: each size check alone survives, because they are equivalent; removing both is killed by the new truncated case.
  - I4 survives, and I agree it's equivalent: an empty path fails the size read, and an empty stamp never equals a real
    one. The new test pins the behaviour anyway.
- **W6.** The delete section returns early off Windows, so it's never offered. Built clean on Linux.

**Mutations of the new detector branch** (scratch copy, each restored, clean run after: no failures). 14 of 15 killed:
- file_backed ignored; always mounted; the finder skips mounted; the finder reports the wrong kind; the finder drops the
  backing file;
- the mounted headline or the mounted detail removed;
- mounted beats `default.xex`; mounted at any size;
- the label always or never 360; `contains` instead of `starts_with`; case-sensitive; the XGD headline replaced by "if".

Survived: the finder drops the label (R2). Also survived: the folder fsyncs removed, or their errors ignored (R3).

**Findings**
1. **R1 Low.** The mounted message ignores the label. Any small DVD-Video image the player has mounted (a home video, a
   DVD single, another 360 game's .iso) gets "Your game file is open as drive E:. That's fine." and a "Use this file"
   button for that image. Safe, since the probe refuses it like a picked file, but the claim is wrong. Suggestion:
   certain wording only with an `XGD*` label, otherwise "If drive E: is your game file open...".
2. **R2 Low (tests).** No test checks that `FindDiscToExplain` carries the label. Dropping it makes every real 360 disc
   get only the "If..." headline. That is the safe direction, so it isn't harmful, but it's one `CHECK(found->label ==
   ...)` in `disc_found_among_several_drives`.
3. **R3 Nit.** The new folder fsync (off Windows) has no test.
   - It's dead in practice: `FlushInstalledFiles` is only called before a delete, and W6 stops the delete being offered
     off Windows.
   - It syncs only each file's own folder, not the folders above it that the install created.
   - Fine to leave as is. Not worth a test while the delete is Windows-only.
4. **R4 Nit.** The "found that same file" test compares paths exactly. A different spelling of the same path (case,
   `..`) shows two "Use this file" buttons for one file. Both work.

**Not tested.** Installing from the .iso while it's mounted, with "delete" ticked. Windows will most likely refuse to
recycle a mounted image. That lands in `kFailed` ("couldn't be deleted ... still there"), and the install is kept, so it
isn't a risk.
