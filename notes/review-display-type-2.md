# Re-review of the PR #47 fix commits (Display type)

**Verdict: merge.** Both review findings are fixed and I found no new bugs. I have one small comment about the notes, and it doesn't block the merge. I didn't run the game or build the SDK (see "What I didn't do").

## What I checked

**1. Is `Install()` after the config and command line, and before the game's first ramp build? Yes.**
- In `App::Init` (SDK `src/app/app.cpp`, about lines 379–405) the order is: `OnConfigure`, then the command line is parsed, then the config file is loaded, then `ApplyEnvironment`, then `rex::Init`.
- `rex::Init` connects the modules. `KernelModule::Connect` registers `kernel.display_gamma_type` at that point.
- After that come `Freeze(kInitOnly)` and then `OnInit`. The port calls `display_type::Install()` from `OnInit` (`port/src/main.cpp:109`).
- The game only starts later, in `TitleApp::LaunchTitle` (Load, OnTitleLaunch, Launch). So the generation stored at install is the one the game's first ramp build reads.
- If the setting changes between install and the first ramp build, you get one extra rebuild on the first frame. That costs nothing.

**2. What if the setting is missing or the lookup returns null? It's safe.**
- `g_setting` is null, `g_refresh` starts as `nullopt`, and every frame reports `nullopt`, which never counts as a change.
- `g_setting->GetText()` only runs when there is a change, and a change needs a non-null generation. So nothing ever reads through a null pointer.
- `OnFrame` only exists because `Install` registers it, and `Install` always sets up `g_refresh` first.

**3. Can the pointer go stale if settings are reloaded? No.**
- The setting belongs to `KernelModule::kernel_settings_`. It is only unregistered in `KernelModule::Disconnect` when the app shuts down, after the title has stopped.
- Restarting the title (`RestartTitle`) doesn't recreate the kernel module.
- Loading or restoring settings writes to the same objects, which raises their generation. That generation can be read from any thread, as `setting.h` documents.

**4. Is there a path where a change never reaches the game, or a rebuild every frame? No.**
- Any change to the generation leads to exactly one rebuild on the next world tick. That includes changes made before the first frame, and changes like A→B→A between two ticks, which gives one harmless rebuild.
- A rebuild every frame would need the generation to change every frame.
- A change while the world isn't ticking (loading) is caught on the next tick.
- Across a title restart, an unchanged setting doesn't ask for a rebuild. A changed one asks once, which is redundant with the game's own rebuild at boot but harmless.

**5. Does the SDK test fail with the range widened? Yes, though I checked this by reading the code, not by running it.**
- `SettingBase` rejects a value only when it is strictly below the minimum (`IsBelow(value, *c.min)`, `setting.cpp:527`).
- With `Range{0, 3}`, `display_gamma_power.Set(0.0)` would succeed. Then both `CHECK_FALSE(Set(0.0))` and `CHECK(read().second == 2.4f)` would fail.
- With `Range{1.0, 3.0}` it is rejected, as the test expects.

## Tests I ran
I built `settings_menu_logic_test` at 75e67f4 myself with clang-cl, in my own worktree:

| Version | Result |
|---|---|
| As committed | all passed, exit 0 |
| Install state ignored (`seen_` starts empty, the 4451b66 behaviour) | red: "unchanged since install…" |
| Old comparison `seen_ && generation && *generation != *seen_`, seeded at install | **passes** |
| Remember the generation only when it changed | **passes** |

**Nit (doesn't block the merge):** `notes/brightness.md` says "the 4451b66 rule" and "the last frame not remembered" each turn the unit test red. Two forms of those changes don't:
- The old comparison only differs from the new one when the setting appears after being missing. That can't happen, because `g_setting` is fixed at install.
- Remembering only on a change behaves the same as the committed code.

So there is no real gap in what the test covers. The note just overstates which mutations it catches. You could reword it later, or ignore it.

## What I didn't do
- **No game build and no live log check.** That needs a full build of the SDK branch plus the game, about an hour. The runtime path is unchanged from what the first review checked live: the same lookup by `kSetting`, now done once in `OnInit`, after the kernel has registered the setting. If you want the log check anyway, it's one switch with `--app.config_file` under a `run-` folder.
- **I didn't run the SDK unit test with the range widened.** The result in point 5 comes from reading the code.
- The game was never launched, so I never took `pc.lock` and never sent any input.

## Cleanup
My worktree `<work>\wt-rv-dt2` and `<work>\run-rv-dt2` are removed. I made no commits or pushes, `repo` is clean, and no tracked file was changed. My only lasting trace is a `git fetch` of the SDK fork branch in the repo's submodule.
