# Review: PR #48, feat/recomp-launcher-switch at 55fe4d8 (2026-12-11)

A Windows review of the Recomp Launcher switch (notes/recomp-launcher.md), followed by the fixes
made on the branch afterwards. The review is kept as written; the fixes are at the end.

## The review: draft PR #48 (`feat/recomp-launcher-switch`, 55fe4d8) on Windows

**Verdict: merge.** The switch does what the PR says on Windows. Every write path I traced and ran stays inside the launcher's data folder. AppData, the shortcuts and the updater are left alone. I found no blockers. There is one bug that matters for launcher players, but it is in the SDK and already happens on `main` (finding 1), so it should get its own follow-up rather than hold this PR. Nothing was committed or pushed.

### Windows checks (build-main toolchain, SDK step skipped since the submodule is unchanged; pc.lock held for every run; nothing injected into the desktop)
1. **Non-ASCII data folder:** the path handling works. A data folder with non-ASCII characters and a trailing `\` was accepted, and the wizard ran and verified the files. Once the title starts, though, the game **crashes** (0xC0000005) right after the line `launcher: disc icon: Recomp Launcher, the window only`. This is finding 1 and is not caused by the PR.
2. **Refusal message box:** read with a window-text API inside Dan's desktop session. It was in the foreground, titled "Eat Lead", and its text was correct with the Unicode path intact. I closed it with a WM_CLOSE message, not a click. Exit code was 78 and the missing folder was not created.
3. **Shortcuts:** I compared the Desktop and Start Menu (user and common, .lnk/.url files, with hashes) before and after every launcher-mode run: no differences. The log says "disc icon: Recomp Launcher, the window only".
4. **AppData:** `%APPDATA%\EatLeadRecomp`, `%LOCALAPPDATA%\EatLeadRecomp` and `%TEMP%\EatLead-reports` were listed (51 entries) before and after every run. Zero differences, every time.
5. **Read-only folder** (write denied by permissions): refused with "can't write to", exit 78. The other bad values were also refused with exit 78 and wrote no files anywhere: relative, a file, missing, only spaces, and a trailing space.
6. **Real game window:**
   - The wizard's last page says "Recomp Launcher keeps the game up to date." and has no update checkbox.
   - PC Settings → Updates shows only: Updates come from Recomp Launcher, Verify game files, Open the install wizard, Report a problem, Reset this page. The help text is correct.
   - The log says "updater: off, Recomp Launcher updates this copy".

**Precedence:** with `portable.txt` and an `eatlead.toml` both beside the exe, `RECOMPLAUNCHER_DATA` won and the program folder was unchanged. With `RECOMPLAUNCHER=1` and `portable.txt` but no data folder, there was no updater activity, the `.update` folder was untouched and no `title.ico` was written.

### Code review by write path
- **Config, saves and slots, achievements, mods, install record, logs, the wizard's game copy:** all come from `config_root`/`local_root`, which are the data folder when it is set. The SDK's `GetAppRoot` fallback is never used, because the game sets all four roots itself.
- **Shader cache:** goes to the cache root. The read-only shaders shipped next to the exe are only read.
- **Report fallback:** goes to `{data}\reports`. The first choice is still the Desktop, which is by design.
- **Crash dumps:** the SDK writes none; crashes are logged only.
- **Refusal:** happens before `app.Init`, so no log, config or folder is created.
- **Installer and uninstaller:** unchanged, and the launcher never runs them.
- **The two updater off-switches** (the gates in `update_flow` and `managed_elsewhere` in the updater core) both come from the same `paths.recomp_launcher` flag, so they agree. The settings menu reads the same flag through `StartedByRecompLauncher`.

**Odd values** (tested on Windows with a temporary test, since reverted):
- `RECOMPLAUNCHER`: unset, empty and `0` mean off. `1`, `true`, `false`, a space, `" 0"`, `"0 "` and `00` all mean the launcher is there. That is the PR's stated intent.
- `RECOMPLAUNCHER_DATA`: a trailing `\`, `/` or `\\` is accepted. Leading spaces, only spaces, `C:`, `\no-drive\x` and a quoted path are refused as "not a full path".

### Findings
1. **(Existing bug, not this PR; worth a follow-up)** A non-ASCII **cache** root crashes the game when the title starts. I narrowed it down without the launcher variables: a non-ASCII `--app.cache_root` alone crashes, while a non-ASCII `--app.user_root` alone runs fine. That points at the SDK's shader or patch cache. It also affects direct installs for players whose user name has non-ASCII characters. The PR's comment about a non-ASCII user name surviving is true only for reading the variable.
2. **(Minor)** `RECOMPLAUNCHER_DATA` without `RECOMPLAUNCHER` is treated inconsistently. A bad folder is refused ("the variable is the launcher's word"), but a good one leaves our updater on. The disc-icon code then writes `{data}\title.ico` and edits the installer's shortcuts. The real launcher always sets both variables; the simple fix is to set `recomp_launcher` whenever a data folder is given.
3. **(Minor, message text)**
   - A path with a trailing space is refused as "can't write to", because Windows ignores the trailing space when checking the folder exists, but not when creating a file inside it.
   - A file is reported as "names a folder that doesn't exist".
   - Both should really say "isn't a folder".
4. **(Tests on Windows)**
   - `recomp_launcher_bad_data_folder_is_refused_not_scattered` fails whenever the working folder and `%TEMP%` are on different drives: `fs::relative` returns empty. Run from C: it passes.
   - On Windows, `fs::permissions` can't make the folder unwritable, so the test skips that case. It says "running as root", which is misleading.
   - The only test that reads the environment is Linux-only, so the Windows wide-string reader has no test on Windows.
5. **(Mutation results, PR tests on Windows)** These were caught: removing the trailing-separator strip, removing the launcher check in `TitleIconPath`, and removing the `SaveCachedCheck` gate. These survived:
   - The Windows reader treating any value, even `0` or empty, as the launcher.
   - Removing the folder write test. It survives only on Windows; the Linux test would catch it.

   In the UI layer, the following have no unit tests; only the Linux headless suite or my runs above cover them:
   - the wizard's `!paths.recomp_launcher` guard on `check_on_startup`;
   - the precedence over an `eatlead.toml` beside the exe;
   - the duplicate gates in `update_flow`.
6. **(Nits)**
   - The help bar offers "Space Select" on the note row, where it does nothing.
   - The message box has no owner window, so with the launcher in Big Picture mode it could open behind it.
7. **(Not the PR)** In the PR's launcher test file, `minisign_matches_the_real_tool`, `shader_audit_refuses_microcode_and_bad_lists` and `slots_delete_moves_a_slot_folder_away` fail on Windows. Their sources aren't touched by the PR, but I didn't check them against `main`.
8. **(Side effect of my own testing)** One control run without the variables made a single normal update check against GitHub, as our updater does by default.

**Cleanup:** the review worktree, the `game` junction (removed on its own first, and the disc is intact), the review's run folder (builds, data folders and screenshots, which stayed local), the scheduled task and the lock are all gone. Dan's install and AppData were not touched.

**For Dan:** whether to fix finding 2 in this PR (a one-line change) and open a separate issue for the non-ASCII cache crash.

## Fixes after the review (2026-12-11)
- **Finding 1 (non-ASCII cache root crash):** not fixed here. It is an SDK bug that already happens
  on `main` and has its own task. notes/recomp-launcher.md now says plainly that a non-ASCII data
  folder is only *read* correctly and does not yet work end to end.
- **Finding 2:** a non-empty `RECOMPLAUNCHER_DATA` now sets `recomp_launcher` even without
  `RECOMPLAUNCHER`, so our updater stays off and no `title.ico` or shortcut edits happen. The log
  note says that `RECOMPLAUNCHER` wasn't set. An empty one still counts as not set. Test:
  `recomp_launcher_data_without_recomplauncher_is_the_launcher_too`.
- **Finding 3:** a path that exists but isn't a folder, and on Windows a last name ending in a space
  or a dot, are now refused as "isn't a folder". The headless suite's file case expects that text.
- **Finding 4:**
  - The relative-path case runs from the temp folder itself (`CurrentFolder`), so it passes
    whatever drive the tests start on. Checked from D: with `%TEMP%` on C:, and from C:.
  - The skip line on Windows now says that Windows' read-only flag doesn't stop new files in a
    folder, not "running as root".
  - New Windows-only test `recomp_launcher_reads_the_environment_windows` sets the variables with
    `SetEnvironmentVariableW`: unset, empty and `0` are off; `1`, `yes` and `00` are on; a
    non-ASCII data folder comes through whole.
- **Finding 5:** the Windows-reader mutation ("any value is the launcher") is now caught by that
  test. Removing the folder write test still survives on Windows only: making a folder unwritable
  there needs an ACL, not `fs::permissions`. The Linux test catches it.
- **Finding 6:** the help bar no longer offers Select on a row that does nothing (the Recomp
  Launcher note; `Row::Selectable`, tested in `settings_menu_logic_test`). The refusal message box
  has no window of ours to own it (it opens before the app starts) and another process's window
  shouldn't own it, so it is now `MB_TOPMOST | MB_SETFOREGROUND` instead.
- **Finding 7:** `minisign_matches_the_real_tool`, `shader_audit_refuses_microcode_and_bad_lists`
  and `slots_delete_moves_a_slot_folder_away` fail on Windows on `main` (2b13a5a) too, the same way.
  They live in test_updater.cpp, test_shader_lists.cpp and test_main.cpp, not in the PR's test
  file, and are left for their own fix.

**Mutation runs on Windows after the fixes** (each caught): the Windows reader treating any value
as the launcher; a data folder alone not counting as the launcher; no trailing space/dot check; a
file reported as missing rather than "isn't a folder"; `Row::Selectable` always true.

**Windows run after the fixes** (headless, with all four roots set to a scratch folder and only
`RECOMPLAUNCHER_DATA` set): a file, a folder name with a trailing space and one with a trailing
dot were each refused with "isn't a folder", and a missing folder with "doesn't exist". Every run
exited with code 78 and wrote no roots, config or folder. Launcher unit tests: 243, with only the
three finding 7 tests failing, as on `main`. Port unit tests: all 10 C++ tests pass.
`toml_config_test.sh` can't run on Windows because it builds with `-fPIC`, which has nothing to do
with this PR.
