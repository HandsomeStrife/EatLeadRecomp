# Recomp Launcher integration: research (2026-12-11)

Status: **RESEARCH ONLY.** Nothing was changed, signed up for, submitted or sent. Dan's Windows PC
was not used. Everything below comes from the public site and GitHub repos on 2026-12-11. Their
docs change almost daily, so check them again before building anything.

## Step A: the compatibility switch (built 2026-12-11, branch feat/recomp-launcher-switch)
Dan approved this part only: no manifest, no listing, no account. The guide was read again on
2026-12-11 and says the same as section 1, with one detail that matters: the launcher sets
`RECOMPLAUNCHER`, `RECOMPLAUNCHER_VERSION`, `RECOMPLAUNCHER_MODE` and `RECOMPLAUNCHER_PAD` for
**every** game it starts, but `RECOMPLAUNCHER_DATA` only for games that ship a `recomplauncher.json`,
and it makes that folder before the game starts. Since we ship no manifest yet, a launcher player
today gets `RECOMPLAUNCHER=1` alone.

**What the game does now**
- `RECOMPLAUNCHER` set (any value but empty or `0`), or a non-empty `RECOMPLAUNCHER_DATA` on its
  own (the launcher always sets both, so a data folder is its word too): our updater is off. No startup check of
  `.update` (no "update was interrupted" notice, no failed-boot rollback offer, no rollback the
  settings asked for, no cached update offer), no background check, no health timer. The gate is
  in two layers: `update_flow.cpp` skips each step, and `UpdaterContext::managed_elsewhere` makes
  the updater core itself refuse to fetch, read or write `.update`. Turning ours off by mistake
  only costs an update the launcher brings anyway; leaving it on next to the launcher's would
  have two updaters on one folder, so any non-`0` value counts.
- PC Settings, Updates: the update check, channel, interval, keep-previous and rollback rows are
  hidden, and a row "Updates come from Recomp Launcher" explains why. Verify game files, the
  install wizard and Report a problem still work. Reset page / Reset all leave the hidden updater
  settings alone. The wizard's Done page says the launcher keeps the game up to date instead of
  offering the update checkbox.
- The disc-icon shortcut edits are skipped (`TitleIconPath` is empty, as in portable mode): no
  `title.ico`, no shortcut touched. The window still shows the disc icon.
- `RECOMPLAUNCHER_DATA` set: both roots are that folder, so `eatlead.toml`, `install.toml`,
  `user\` (and the save slots, backups and achievements under it), `mods\`, `cache\` (the shader
  cache), `logs\` and the problem reports' fallback `reports\` all go there, and the wizard's
  suggested game copy is `{data}\game`. It wins over `portable.txt` and over an `eatlead.toml`
  beside the exe, as the guide asks. Problem reports say "Recomp Launcher: yes/no" in system.txt.
  The variable is read wide on Windows, so a folder with non-ASCII characters is read correctly,
  but **a non-ASCII data folder doesn't work end to end yet**: the game crashes when the title
  starts with a non-ASCII cache root (an SDK bug that also hits direct installs under a non-ASCII
  user name, and has its own follow-up).
- `RECOMPLAUNCHER` without `RECOMPLAUNCHER_DATA` (what a launcher player gets until we ship a
  manifest): the folders are chosen as before. The launcher installs the portable zip, which has
  `portable.txt`, so everything goes into the install folder; the guide allows writing there and
  the launcher keeps files the game made across updates. Without `portable.txt`, the usual
  `%APPDATA%`/`%LOCALAPPDATA%`.
- The variables are read once per run and a data folder is checked once (its write test makes a
  file), so a passing virus scanner can't refuse it halfway through a session.
- Nothing is migrated, copied or deleted from `%APPDATA%`/`%LOCALAPPDATA%`. A player who had a
  direct install keeps those folders untouched; the launcher copy starts with its own.

**A bad `RECOMPLAUNCHER_DATA`: the decision**
- **Empty:** treated as not set (the usual folders), with a log line. Nothing was given, so there is
  nothing to scatter, and it is what the launcher does for a game without a manifest.
- **Relative, missing, not a folder, or not writable: the game refuses to start.** A file, or on
  Windows a name ending in a space or a dot (which Windows finds as the folder without it, then
  can't write in), is reported as "isn't a folder". It shows a
  message box (stderr too; no box with `--kernel.headless`) saying which and why, and exits with
  code 78. Nothing is written anywhere: no log, no config, no folder made.
- Why not fall back to `%APPDATA%`: the variable is the launcher telling us where this player's
  saves are. Falling back would start that player with no saves (or an old direct install's),
  and anything they then saved would land outside the launcher's folder, missed by its backups
  and cloud sync, and split from their real progress. A relative path depends on the folder the
  game happened to start in, which scatters by definition. A missing folder is never created,
  because the launcher always makes it first: missing means a moved or unplugged folder, and an
  empty new one would look like lost saves.
- When does it fire on legitimate use? Never, as far as the guide says: the folder is made before
  the game starts, and under Proton it is a `Z:\...` path, which is absolute to the Windows exe.
  If it does fire, the fix is to start from the launcher again or correct the launch option; the
  player's data is untouched either way.

**Tests:** `port/launcher/tests/test_recomp_launcher.cpp` (path selection, refusals, the
environment, the updater core gate with a counting transport), `TestRecompLauncher` in
`port/tests/settings_menu_logic_test.cpp`, and `port/tests/headless/recomp_launcher_suite.sh`
(installed copies with and without the variables). Results and mutation runs: the PR.

**Windows check:** done on Dan's PC on 2026-12-11; the review and the fixes made after it are in
`notes/review-recomp-launcher-switch.md`.

## Sources read
- https://recomplauncher.com/sdk, https://recomplauncher.com/, and the developer guide
  https://recomplauncher.com/sdk-files/guide.md, read in full. It is the same text as
  `docs/DEVELOPERS.md` in the repo.
- Repo https://github.com/elripalda/RecompLauncher: README, `docs/ADD-SUPPORT.md`, `SECURITY.md`,
  `docs/PROJECT-ASSOCIATION.md` and `docs/recomplauncher.schema.json` (also served at
  https://recomplauncher.com/schema/recomplauncher.json). I also looked at the repo metadata,
  contributors and releases through the GitHub API.
- Terms and privacy: https://recomplauncher.com/terms (the page needs JavaScript; I rendered it
  read-only).
- The public catalogue https://recomplauncher.com/pc-catalog-web.json, and a GitHub code search for
  repos that ship a `recomplauncher.json`.
- Not read: the Discord, `SETUP-INPUTS.md` in detail, the RecompAchievements docs, and the
  example manifests beyond what the guide quotes.

## 1. What it is, and who runs it
- **What it is:** a desktop app (Tauri) for Windows, Linux, Mac and Steam Deck, with a Big Picture
  mode and an Android build. It lists PC "recomps" and ports, installs them from the developer's
  **own GitHub releases**, keeps them updated, and starts them. The site also runs
  "RecompStore", a homebrew store for jailbroken PS5s.
- **Who runs it:** Ruben Ripalda (GitHub `elripalda`, site ripalda.dev). The contact in the terms is
  ruben@recomplauncher.com, and SECURITY.md is written in the first person. It is effectively one
  maintainer plus a few contributors (Xarishark, 456 commits; thehobbit85, 81). It is funded
  through Patreon and Ko-fi.
- **Is it established?** It is very new but has grown fast:
  - The repo was created on **2026-10-29**, six weeks ago, and was last pushed today.
  - It has 5,688 stars, 153 forks and 301 open issues.
  - The launcher is still in beta: the latest release is `v0.95.0-beta.1` (2026-12-03), and
    "RecompLauncher 1.0" is mentioned as a future breaking point.
  - The catalogue has 2,880 entries, including **374 Xbox 360 projects**. Unleashed Recompiled
    shows 771k downloads.
  - GitHub code search finds about **381 repos** that ship a `recomplauncher.json`.
  - So it is popular but young. It has a single owner, its format is still moving (fields are being
    deprecated before 1.0), and its docs change constantly.
- **Licence:** the launcher is **GPL-3.0**. That doesn't matter to us unless we copy its code; we
  would only write a JSON file. RecompAchievements (the C library) has no licence GitHub can
  detect (`NOASSERTION`), so check it before linking anything.

### What the SDK offers
"SDK" here mostly means **one JSON file, `recomplauncher.json`, shipped inside each release zip**.
There is no required library to link.

| Feature | How it works |
|-|-|
| Listing / discovery | The catalogue on recomplauncher.com. You submit the GitHub repo, or the store may list it anyway (see 3c). A free developer account (sign in with GitHub) lets you "claim" the page: a verified badge, page and art editing, stats, player reports with logs, and faster review. |
| Install | Downloads the release asset whose name says the OS and CPU (`...-Windows-x64.zip`), checks it against **GitHub's own SHA-256**, and unzips it into a game folder. It **never runs installers** (`.msi` or setup `.exe`). |
| Updates | The latest full GitHub release. Each update unpacks over the folder all at once: it either completes or rolls back. Files the game made are kept, and auto-update is opt-in for players. **GitHub pre-releases are betas** that players can join if the launcher team opens them. |
| Launch | `start.program` / `args` / `env`, with placeholders `{install}`, `{data}` and `{input:<id>}`. It sets `RECOMPLAUNCHER=1`, `RECOMPLAUNCHER_VERSION`, `RECOMPLAUNCHER_MODE` (bigpicture or desktop), `RECOMPLAUNCHER_PAD` (xbox or playstation) and `RECOMPLAUNCHER_DATA`. |
| Disc images ("Easy Setup") | `inputs`: the player drops in their own ISO. It is checked by title ID (`check.ids`, read from `default.xex` on Xbox 360) and, if `dumps` are given, by CRC32 against Redump values, which earns a "verified" badge. The launcher can also scan the player's folders for a matching copy. The path is then passed to the game. |
| Setup step | `prepare`: our exe runs **with no window**, prints `progress 0.4 text` lines, can reject a pick with `wrong-input <id> <reason>`, and lists `done` files. It runs again after **every** new release, so it has to detect "already built" and exit quickly. |
| Settings | `config` (edits our TOML, INI or JSON line by line and keeps comments) plus `settings` (choices, sliders, key bindings), shown on the game page and in Big Picture mode. |
| Saves | `saves`: paths. The launcher backs them up after each session (keeps the last 10), and **cloud sync to their servers** is available for signed-in players. |
| Crash/problem UX | `exit_codes` gives our message instead of a crash dialog. `folders.logs` attaches our newest `.log` to the player's report. "How did it run?" reports appear on the game page. |
| Mods | A `folders.mods` folder plus an "Open Mods Folder" action. Thunderstore and GameBanana sources exist. |
| Achievements | A separate C library, RecompAchievements. Xbox 360 recomps "on a recent ReXGlue build may already work without any change" (it reads the game's own achievements). Optional. |
| Developer tools | The launcher has a Developer tab: "Add a build" points at a local folder and checks the manifest (paths, schema, writes outside allowed folders) with no upload. |

## 2. What an integration would need from us
1. **A `recomplauncher.json`** at the top of the release zip, kept in the repo and copied in by
   `release.ps1`. Minimal shape for us (illustrative, NOT validated):
   ```json
   {
     "$schema": "https://recomplauncher.com/schema/recomplauncher.json",
     "format": 1,
     "repo": "HandsomeStrife/EatLeadRecomp",
     "start": { "program": ["eatlead.exe"] },
     "saves": ["{data}/user"],
     "folders": { "logs": [{ "path": "{data}/logs" }] }
   }
   ```
   The deeper version adds:
   - an `inputs` entry `game` with `check.ids: ["445007EB"]` (our title ID, from
     `port/launcher/tests/fixtures.h`)
   - `dumps` with the Redump size and CRC32. Dan's ISO is 7,835,492,352 bytes; the CRC must be
     taken from Redump, not guessed.
   - `prepare` for the copy and shader recipe
   - `config`/`settings` over `eatlead.toml`
   - `exit_codes`
2. **The release asset name has to fit.** `EatLeadRecomp-<v>-win-x64.zip` probably matches, because
   the guide says builds for ARM say `arm64`, so x64 is the default. We should confirm it with the
   Developer tab, or rename it to `...-Windows-x64.zip`. `EatLeadSetup.exe` would be ignored, which
   is what we want. Our `update.toml`/`SHA256SUMS` and `.minisig` files are already ignored as
   "extras" (`.sig`/`.asc`/`.sha256` names are skipped; check that `update.toml` and `.minisig`
   aren't mistaken for the game).
3. **No signature work.** The launcher checks only GitHub's SHA-256 digests. It does not read our
   minisign signatures.
4. **No library to link.** Achievements are optional and separate.
5. **Code changes in the exe:**
   - **Required:** when `RECOMPLAUNCHER=1`, turn off our updater completely: no feed check, no
     prompt, no "check for updates" row, no rollback offer. Show "RecompLauncher keeps this up to
     date" instead. Their rule: "Never update yourself when `RECOMPLAUNCHER=1`."
   - **Required:** when `RECOMPLAUNCHER_DATA` is set, put *everything* there, so `config_root`
     and `local_root` both become `{data}`. That covers `eatlead.toml`, `install.toml`, `user\`
     saves, `mods\`, `cache\` (as `{data}/cache`, which their backups skip), and `logs\`. The
     wizard's default game folder should also go under `{data}`. This is a small change in
     `ResolvePaths` (`port/launcher/core/paths.cpp`), the same shape as our existing
     `portable.txt` mode. Their rule says `RECOMPLAUNCHER_DATA` wins over `portable.txt`.
   - **Optional (Easy Setup):** take the ISO path from the launcher. We already have
     `--title.game_root=<path>` (`port/launcher/ui/launcher.cpp:436`), but today it means
     **dev mode** and skips our wizard, install record and checks. So we would need a proper
     "the launcher gave me this disc" path (for example `--game=<iso>`) that still runs our
     version check and shader preparation.
   - **Optional:** a headless `--prepare --game=<iso> --data=<dir>` mode that runs the install
     job and shader recipe, printing `progress` lines and `wrong-input game <reason>` on a bad
     disc. It must also print `progress 1 Already built` when nothing changed. Most of the logic
     exists in `install_job`/`shader_prep_job`/`disc_tool`; this would wrap it in a CLI.
   - **Optional:** read `RECOMPLAUNCHER_MODE=bigpicture` to start full screen, and
     `RECOMPLAUNCHER_PAD` for the default button glyphs.

## 3. Overlap and conflict with what we have

| Ours | Theirs | Result |
|-|-|-|
| Inno Setup `EatLeadSetup.exe` | Never runs installers | No conflict: the launcher would use our portable zip. Their "Not allowed" list bans an installer *as the only download*; we already ship a zip. |
| In-game install wizard (pick ISO, check it, extract or play from ISO) | Easy Setup + `prepare` | **Overlap, but not a clash.** With just `start`, our wizard runs as normal inside the launcher, so the player picks the ISO in our window, not theirs. That works, but the launcher marks Easy Setup as "not there yet". Full Easy Setup means a headless prepare mode (2.5). |
| ISO checks (default.xex size and XXH3, title, region diagnosis) | `check.ids` by title ID, optional Redump CRC32 | Theirs is coarser. We should keep ours as the real check and print `wrong-input` when it fails. |
| Signed auto-updater (minisign, `update.toml`), beta feed (`beta-channel` release) | Installs every GitHub full release; pre-releases become opt-in betas | **Real conflict: two updaters on one folder.** Ours must be off under the launcher. Players there get updates verified only by GitHub SHA-256, **without our minisign check**, so a hijacked GitHub account or a malicious asset would reach them. The launcher does scan every release on VirusTotal or ClamAV and holds unverified developers' releases until the scan is done. Our own `beta-channel` pseudo-release is a pre-release, so it may need care: it has no zip, so it should be ignored, but we should check it never shows up as a "beta". |
| Rollback after two failed boots | Players can switch between beta and stable; an update is all-or-nothing; "goes back to an older one" is mentioned | They have no automatic failed-boot rollback. Under the launcher, ours is gone with the updater. Acceptable. |
| Save slots, resume (`user\` under `%APPDATA%`) | `saves` backup plus cloud sync, but only if saves are under `{data}` | Fine once the `RECOMPLAUNCHER_DATA` mapping exists. Without it, saves stay in `%APPDATA%`, which their rules treat as an error, and are left behind on uninstall or move. |
| Report a problem (zip on the Desktop, scrubbed) | Crash report with our newest `.log`, sent to *their* site; player can copy setup-step output | Both can exist. Note: their reports go to recomplauncher.com, and we would only see them through a developer account. |
| `portable.txt` mode | `{data}` | Same idea. `RECOMPLAUNCHER_DATA` wins when set. |

**Can we support both?** Yes, and it is the intended model: one GitHub release containing
`EatLeadSetup.exe` (direct download, our wizard and our signed updater) plus the portable zip with
`recomplauncher.json` inside (the launcher's input). The only behavioural fork is the two
environment variables: launcher present means our updater is off and data goes to `{data}`.
Without them, nothing changes for direct-download players. ADD-SUPPORT.md itself requires that
"without the new arguments, the game must start and behave exactly as before."

### 3c. We may get listed whether we opt in or not
- The catalogue lists many projects that never shipped a manifest. Anyone can "submit a game" with
  a repo URL, and the store "can turn on a profile of its own, by hand" for projects that decline.
- **EatLeadRecomp is not in the catalogue today** (checked `pc-catalog-web.json`), and the repo is
  public.
- **If someone lists it without us**, launcher users get our portable zip with our updater still
  on. Our updater and theirs would then both write into the same folder, and our saves would live
  in `%APPDATA%`, outside the folder the launcher manages.
- **So the `RECOMPLAUNCHER=1` updater-off switch is worth doing even if Dan never wants a
  listing.** It is small, defensive, and does nothing for anyone else.

## 4. Our hard rules against their model

| Rule | Respected? |
|-|-|
| No game data in any release | **Yes.** Their first standard is "Never ship game files", and SECURITY.md says releases are checked for files that look like game data and those aren't listed. Our `release.ps1` audit stays the real guard. **Check:** our `.xpso` pipeline list and shader recipe (hashes, offsets, XOR deltas) are not game bytes, but an automated "looks like game data" scan might flag them. Worth knowing before submitting. |
| User supplies the ISO | **Yes.** Easy Setup takes the player's own file, and their guide forbids downloading game data or keys in setup. |
| Signing key never leaves Dan's PC | **Yes, untouched.** They never ask for a key, and the launcher ignores our signatures. Releases stay built and signed on Dan's PC by `release.ps1`. The catch is the other way round: launcher players don't get the *benefit* of our signatures (see section 3). |
| Nothing private published | **Mostly fine, with decisions for Dan:** the developer account (GitHub sign-in, which also gives them his email); player crash and "how did it run" reports, our logs and PC specs going to their server; cloud saves held by them; their own usage telemetry about players (90-day retention, opt-out). None of it involves our private files, PDBs or keys; our `private\` PDB folder is never uploaded anyway. The manifest itself is public and harmless. |

## 5. Effort, risk, and a recommended plan

**Effort**
- *Step A (defensive, no listing):* updater-off on `RECOMPLAUNCHER=1`, data roots from
  `RECOMPLAUNCHER_DATA`, and tests. About **half a day to a day**, plus one Windows check.
  Touches `paths.cpp`, the update flow and settings rows, and the settings-menu update rows.
- *Step B (minimal manifest):* `recomplauncher.json` with `start`, `saves`, `folders.logs` and
  `exit_codes`, copied into the zip by `release.ps1`, then checked in the launcher's Developer tab
  ("Add a build", local only, no account needed). **Under a day.** Our in-game wizard still does
  setup.
- *Step C (Easy Setup):* `inputs.game` with `check.ids` and Redump `dumps`, a headless
  `--prepare` CLI wrapping install and shader prep with progress and `wrong-input` lines, the
  "already built" fast path, and `keeps_copy`/`done`. About **2 to 4 days** plus Windows testing,
  mainly because of the rebuild-after-every-release rule and the interaction with shader-cache
  invalidation.
- *Step D (optional):* `settings` over `eatlead.toml`, a Big Picture start, RecompAchievements.
  Each is separate and can wait.

**Risks**
- **A young, single-maintainer platform with a moving spec.** The schema is "format 1" but is
  already deprecating fields before 1.0. Expect to revisit the manifest.
- **Loss of our update verification for launcher users.** It is an accepted trade-off, but it
  should be said in our README.
- **Two update paths to support.** Bug reports will say "I updated in the launcher", which means a
  different folder layout, logs in `{data}`, and no `install.toml` in `%APPDATA%`. Our "Report a
  problem" button should note when it is running under the launcher.
- **Legal profile:** the site advertises a lot of ports, including jailbroken-PS5 homebrew.
  Being listed associates us with that catalogue. That is a judgement call, not a technical
  issue.
- **Playtest status:** our releases are pre-releases (`0.1.0-playtest.N`). The launcher installs
  only the *latest full release*, so **there is nothing for it to install until we cut a
  non-prerelease**, unless their team opens our pre-release as a beta.

**Recommended plan**
1. **Do Step A now**, whatever Dan decides about listing. It protects us if someone lists the
   game, and it costs players nothing.
2. **Step B after the first non-playtest release:** ship the minimal manifest and test it in the
   launcher's Developer tab on a test PC. Still no account and no submission.
3. **Only then decide on listing** (Dan): submit or claim the page, and use a developer account.
4. **Step C** once the listing exists and we see real launcher players; that is when Easy Setup
   pays off.

## Decisions for Dan
1. **Do we want to be listed at all?** Consider the association with the wider catalogue and the
   RecompStore PS5 homebrew side, and that we would support a second install and update path.
2. **Developer account:** signing in with GitHub, claiming the page, and accepting their terms
   (https://recomplauncher.com/terms, "last updated November 2026"). Those terms cover the
   account and telemetry. I found **no separate developer agreement or ToS for listed
   projects**.
3. **Is it acceptable that launcher players update without our minisign check**, trusting GitHub
   SHA-256 plus their VirusTotal scan?
4. **Player data going to a third party:** crash and log reports and cloud saves for launcher
   players. Our logs are scrubbed of user names, but check that this is fine.
5. **Release naming:** keep `-win-x64` or switch to `-Windows-x64`. The second is safer for
   their picker, but our updater manifest URL includes the name.
6. **When:** wait for the first full (non-pre-release) version, since the launcher ignores
   pre-releases by default.
