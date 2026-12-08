# Release dry run: main 2ee3fc0 as 0.1.0-playtest.1 (2026-12-08)

`release/release.ps1` was run on Dan's PC against main 2ee3fc0, in a fresh clone. Nothing was published:
there are no tags, no GitHub releases and no uploads. The signing key was a throwaway made for this run and
deleted afterwards. Run by matt-hazard-installer.

## How it was run
- **The folder:** a fresh `git clone` into `D:\matt-hazard\wt-release-dryrun`, checked out at 2ee3fc0.
  - `game` is a junction to `D:\matt-hazard\game`, so the disc stays where it is.
  - `tools\innosetup` (6.7) and `tools\minisign` (2.0) were copied from the installer tree.
- **The SDK:** built from the pinned submodule with `scripts\build-sdk.ps1` (v0.13.1-11-gf0c1a4a7) in about 4 minutes.
- **The key:** a throwaway, made with `minisign -G -E -W` in `%TEMP%\eatlead-dryrun-throwaway-key`.
  - Its public half was copied to `release\minisign.pub` in the clone, and `EATLEAD_MINISIGN_KEY` pointed at the secret.
  - After the run, both the key folder and the clone's `minisign.pub` were deleted.
  - Nothing of it is in git. The dry-run exe trusts only that deleted key, so it can never take a real update.
- **The command:** `release.ps1 -Version 0.1.0-playtest.1 -Jobs 12`. It exited 0, and every step passed:
  - the CHANGELOG section;
  - the `default.xex` hash;
  - an Ed25519 key;
  - the build, about 45 s;
  - the exe reporting `0.1.0-playtest.1`;
  - `audit-stage`;
  - all DLL imports resolved;
  - packaging;
  - signing, checked against the public key.

## Results
| File | Size |
|-|-|
| `EatLeadSetup.exe` | 10,744,582 bytes (10.2 MB) |
| `EatLeadRecomp-0.1.0-playtest.1-win-x64.zip` | 15,066,480 bytes (14.4 MB); 35 entries, 40 MB unpacked |
| `update.toml` + `.minisig`, `SHA256SUMS` + `.minisig`, `notes.md` | small |

`private\` holds only `configure.log` and `build.log`. This build makes no PDBs, so there were none to keep.

**What's in the zip:**
- `eatlead.exe` (19.9 MB);
- the 18 `rex*.dll`;
- `SDL3.dll` and `TracyClient.dll`;
- the app-local VC++ runtime: `vcruntime140*`, `msvcp140*`, `concrt140` and `vccorlib140`;
- `LICENSE.txt`, `README.txt`, `THIRD_PARTY_NOTICES.txt` and `portable.txt`.

**No game data, PDBs, map files or generated C++:**
- **File types:** no entry has a forbidden extension. The list checked was `.pdb .map .xex .xexp .iso .cpp .cc .c .h .hpp .inl .xsh
  .xpso .rgn .bin .ilk .lib .key .minisig .log`. No entry is under `generated/`, `game/`, `disc/` or `private/`.
  `audit-stage` also passed: it checks extensions, the disc manifest's file hashes and XEX headers.
- **`XEX2` in `eatlead.exe`:** it appears twice, both times next to `LIVE` and `PIRS` in the launcher's file-type checks. It is
  code, not an embedded executable.
- **The `rexguest` section:** `eatlead.exe`'s 15.6 MB `rexguest` section is the compiled recompiled functions.
  - The generated C++ (144 files, on the server) has no embedded byte arrays.
  - So the game's data still comes only from the player's disc at run time.
  - The exe carries machine code translated from the game's code, which is what a recompilation ships.
- **GPL disassembler:** the binutils-derived PowerPC disassembler (`thirdparty/disasm`) is not in any shipped file. The SDK's
  link audit limits it to the code generator, which isn't staged. No shipped binary contains its strings.

**The notices are complete:**
- `THIRD_PARTY_NOTICES.txt` in the zip is byte-identical to the repo's. It has 26 entries, both AMD FidelityFX entries included
  (CAS, and FSR 1 with EASU and RCAS).
- Checked against the SDK's `thirdparty/` and `docs/licenses/`:
  - every component linked into a shipped DLL has an entry;
  - catch2, inja, MoltenVK and disasm are left out correctly: they are test-only, codegen-only, macOS-only or not shipped;
  - Vulkan-Headers falls under the Vulkan entries.

**Signatures and sums:**
- `update.toml.minisig` and `SHA256SUMS.minisig` verify against the throwaway key.
- All three `SHA256SUMS` lines match.
- `update.toml` lists 34 files, channel `beta`, and the right download URL.

**Setup installs and uninstalls cleanly.** This was a silent run, under the PC lock, and the game was never started.
- **Install:** `EatLeadSetup.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /DIR=%TEMP%\eatlead-dryrun-install`.
  - It exited 0 in 1 s.
  - All 34 staged files are installed byte-identical. `portable.txt` is not installed (correct), and the only extras are
    `unins000.exe/.dat`.
  - It created the Start menu and desktop shortcuts, which point at the temp folder's `eatlead.exe`.
  - The uninstall entry reads "Eat Lead PC port 0.1.0-playtest.1".
- **Uninstall:** `unins000.exe /VERYSILENT` exited 0 in 2 s.
  - The folder, the uninstall entry and both shortcuts are gone.
  - `%LOCALAPPDATA%\EatLeadRecomp`, `%APPDATA%\EatLeadRecomp` and `%LOCALAPPDATA%\Programs\EatLeadRecomp` are as before
    (absent).
  - Before the run, Dan's account had no install of the game, so no real install was touched.
- **Not covered by a silent run:**
  - the interactive uninstall questions (deleting the game files, and the saves and settings);
  - the "Start Eat Lead" box at the end of Setup;
  - an upgrade over an older version (there is none yet).

## What would block a first playtest release
1. **There is no release signing key.**
   - `release.ps1` refuses to build without `release\minisign.pub` unless given `-AllowUnsigned`, and `-Publish` refuses
     unsigned output.
   - Dan makes the key once on the PC (RELEASING.md, one-time setup, `minisign -G -E`), keeps the secret only there plus an
     offline backup, and commits `release\minisign.pub`.
   - Builds made before that can never update themselves.
2. **The update notes started with a byte-order mark. Fixed on this branch.**
   - `release.ps1` wrote `notes.md` with `Set-Content -Encoding UTF8`, which in Windows PowerShell 5.1 adds a BOM.
     `make-update` copied it into `update.toml`, so the notes string began `EF BB BF`. Every update offer after the first
     release would have shown it.
   - **The fix:** `release.ps1` now writes `notes.md` as UTF-8 without a BOM (`Write-Utf8NoBom`). After `make-update`, it
     stops the release if `notes.md` or `update.toml` contains a BOM anywhere. `-Publish` checks both files again before
     uploading.
   - **Checked on the PC** in the dry-run clone, with `-SkipBuild -AllowUnsigned`:
     - with the fix, it exits 0, and the notes now begin `notes = '''The first playtest build.`;
     - with the old `Set-Content` line put back, it stops: "notes.md contains a UTF-8 byte-order mark (at byte 0)";
     - with the old line put back and only `update.toml` checked, it stops at byte 315 of `update.toml`.
3. **No shipped shader lists or recipes are packaged.** Left to the shaders worker (its job).
   - `release.ps1` stages no `data\shaders\`, and the repo has no lists. So on a player's PC the Preparing shaders page has
     nothing to prepare and moves on at once (installer.md, "With no shipped lists").
   - What first play then looks like depends on the runtime's "Optimising shaders" screen and the player's own empty cache.
   - The README says "no stutter on first play" is done. Either ship the lists, or say less until they ship.
   - Shipping them also needs the release-script check from installer.md: the lists' storage version must equal the built
     SDK's.
4. **`release/make_notices.py` has no FidelityFX entries.** Left to the shaders worker: the fix already exists on its branch.
   - The notices file has them, because they were added by hand in ad291f3.
   - Regenerating the file with the script would silently drop both. Add the two entries to the script, using the SDK's
     `docs/licenses/FidelityFX-CAS` and `FidelityFX-FSR`.

**Not blockers, but worth knowing:**
- **No PDBs:** the release keeps none. RELEASING.md says `private\` holds the PDBs for crash reports, but the Release preset
  writes none, so crash dumps from playtesters can't be symbolised. Before the playtest, consider building with debug info
  (`-g` with `/DEBUG` linking) for the private copy.
- **Build paths:** `rexkernel.dll` contains 24 build paths of FFmpeg sources, such as
  `D:/matt-hazard/wt-release-dryrun/third_party/rexglue-sdk/thirdparty/FFmpeg/libavcodec/...`. They are compile-time file
  names from asserts. They hold no user name, but they show the build folder. A `-ffile-prefix-map` in the SDK build would
  remove them; the SDK belongs to the shaders worker. No shipped file contains `C:\Users\dan`.
- **Unsigned exe:** the exe and Setup have no Authenticode signature, so SmartScreen warns. PLAYTEST.md already explains
  "Windows protected your PC".
- **Unchecked by hand:** the interactive uninstall prompts and the Setup-then-wizard path still need one human pass on a clean
  Windows user before publishing. RELEASING.md, step 3, already asks for this.

## The Preparing shaders page's Quit (fix/shaders-quit-button)
- **The change:** the page's Quit is now a button on the page, like the startup dialog's, instead of the footer's small link.
  The footer no longer shows the link on that page.
- **`QuitPlacementFor(page)`** decides where each page puts Quit. It is tested, and the test catches all 4 mutations tried.
- **Real clicks on the PC**, under the lock, with this branch built against the dry-run SDK:
  - the button is there from the first frame;
  - clicking it at 2 s (before Skip) and at 12 s (below Skip) closed the game, logged `shaders: not prepared`, and
    wrote no `prepared.toml`.
