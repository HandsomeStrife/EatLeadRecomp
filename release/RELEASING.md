# Releasing

Releases are built on the Windows build PC, which has the extracted disc in `game\disc`. CI never
sees the game. One command does everything; publishing is a separate, confirmed step.

## One-time setup (on the build PC)
1. **Tools in `tools\` (no installs needed):**
   - `tools\innosetup\`: Inno Setup 6.7 in portable mode,
     `innosetup-6.7.4.exe /PORTABLE=1 /CURRENTUSER /VERYSILENT /SUPPRESSMSGBOXES /DIR=<repo>\tools\innosetup`.
   - `tools\minisign\minisign.exe`: from the minisign Windows release zip. Check its signature first.
   - The GitHub CLI `gh`, logged in, only for publishing.
2. **The signing key.** Done on 2026-12-09: key ID `7AD2E2C355502E59`, its public half committed as `release\minisign.pub`.
   It was made once, on this PC, with:
   ```
   tools\minisign\minisign.exe -G -E -W -p %USERPROFILE%\.minisign\minisign.pub -s %USERPROFILE%\.minisign\minisign.key
   ```
   - **`-E` matters:** minisign 2.x otherwise makes a post-quantum key that the updater can't read. `release.ps1` checks this.
   - **No password (`-W`), by Dan's choice.** Signing runs unattended. The cost: **anyone who can use Dan's Windows account can sign
     an update that every installed copy will accept.** The file's access is limited to Dan's account (inheritance removed).
   - **The secret key never leaves this PC**, except for one offline backup. It is never committed, copied to a server, or printed.
   - **Backup (Dan's job):** keep one copy of `%USERPROFILE%\.minisign\minisign.key` offline, e.g. on a USB stick kept somewhere
     safe. With no password, that copy can sign too, so guard it the same way.
   - If the secret key is ever lost, players have to download a new version by hand. If it leaks, make a new key and ship a new
     version by hand: builds trust only the key they were compiled with.
   - `release\minisign.pub` is compiled into every build. A launcher test checks that the embedded key is exactly this file.

## Each release
1. Add a `## [0.1.0-playtest.2]` section to `CHANGELOG.md`, in plain English: it is shown to players.
2. Build, check, package and sign. Nothing is uploaded at this stage.
   ```
   powershell -ExecutionPolicy Bypass -File release\release.ps1 -Version 0.1.0-playtest.2
   ```
   - **Refusals:** it stops if:
     - `default.xex` isn't the supported one
     - any game file or `.pdb` would be included
     - a DLL would be missing on a player's PC
     - the exe wasn't built as this version
     - release output, a key, a `.pdb` or a map file is tracked in git
   - **Output** goes to `release\out\<version>\`. `private\` holds PDBs for crash reports; never
     upload it.
3. Install `EatLeadSetup.exe` as a normal Windows user and check it. Then test updating from the
   previous version.
4. Publish:
   ```
   powershell -ExecutionPolicy Bypass -File release\release.ps1 -Version 0.1.0-playtest.2 -Publish -Commit <sha>
   ```
   - **`-Publish` never rebuilds.** It uploads the files in `release\out\<version>\` that you
     tested, after checking:
     - their checksums against the signed `SHA256SUMS`
     - both signatures against `release\minisign.pub`
     - that `update.toml` is for this version
     - that the staged `eatlead.exe` was built as this version and is the one `update.toml` lists
   - Versions with a `-` (`0.1.0-playtest.2`) are GitHub pre-releases.
   - It also refreshes the `beta-channel` release, the feed playtest builds check for updates.
   - Stable versions are found through `releases/latest`.

## What players get
| File | For |
|-|-|
| `EatLeadSetup.exe` | The download: Next, Next, done, a desktop shortcut, and the game starts its setup |
| `EatLeadRecomp-<v>-win-x64.zip` | A portable copy, and the package the updater downloads |
| `update.toml` + `.minisig` | The signed list of files the updater checks |
| `SHA256SUMS` + `.minisig` | For checking downloads by hand |
