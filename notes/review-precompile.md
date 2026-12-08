# Review: PR #12, feature/precompile-wizard at b70ae93 (2026-12-08)

**Scope:** `780b9a4`, `13095a2` and `b70ae93`:
- `core/shader_cache.*`: merging lists, rebuilding the `.xsh`, the lock
- `core/shader_state.*`, `core/shader_prep_job.*`
- the wizard's Preparing page
- the start-up dialog and its `Main` wiring
- `setup.iss`
- 30 new tests

**Spec:** `notes/precompile-interface.md` on feature/precompile-interface (196330e), including W1-W11 and the runtime side's answers and
changes.

**Method:**
- Read every changed line.
- Built the launcher tests from a scratch export (clang-20): **109/109 pass.**
- Ran 12 mutations, all restored. The export was deleted afterwards.
- Dan's PC not touched.

## What I checked and found sound

### The player can't be trapped
- **The wizard page:**
  - Quit is in the footer on the Preparing page, outside the disabled block.
  - Skip appears after 10 s (`kShaderPrepSkipAfter`).
  - Closing the window works throughout.
- **The start-up dialog** (`PrepareShadersAtStart`):
  - It runs its own `RunFrame` loop, which ends on window close, Quit (always shown), or Skip after 10 s.
  - Before 1 s nothing is drawn, but closing the window still works.
- **A failed or skipped run stamps nothing,** so the next start tries again. That's never a loop, because each start offers the same exits.
- **T1** (Skip never offered) is killed by `shader_page_offers_skip_so_a_stall_never_traps_the_player`.

### Player cache data is never deleted
- **A file in another format** (an older build, or the other backend) is set aside as `.old`, never removed. Only an *older* `.old` is
  replaced, as agreed in W11.
- **The player's records and shaders are kept:**
  - `.xsh`: the player's valid shaders go first, and recipes only add.
  - `.xpso`: the union, with the player's records first.
  - Records after a bad one are dropped. The SDK ignores those anyway.
- **A shipped list is refused** when it has a wrong version or records that don't verify. The player's file is then untouched.
- **Every write is to a temporary file, then a rename,** and the cancel flag is checked before each rename.
- **Mutations:**

| # | Mutation | Result |
|-|-|-|
| SetAside | deletes instead of renaming | KILLED (2 tests) |
| D3 | the rebuild drops the player's shaders | KILLED |
| C1 | merge commits after cancel | KILLED |
| C2 | rebuild commits after cancel | KILLED |
| C3 | the job stamps after cancel | KILLED |

### Stamp logic after updates
- `[prepared]` is current only when the exe version, `list_hash`, storage version and game manifest *all* match.
- An update changes `exe_version`, so `PrepareShadersAtStart` runs before the title, and only when the wizard didn't just run it.
- "Verify game files" goes through the wizard page.
- A missing or damaged state file counts as stale, which is the harmless direction.
- **S1, S2 and S3** (each input ignored in turn) are all killed.

### W5: the session lock
- `ShaderCacheLock` uses `LockFileEx` / `flock`, non-blocking. It's a local in `Main`, taken after the update check and before the wizard,
  so it is **held until `Main` returns, after the game has run.** The OS releases it on a crash.
- The descriptor or handle isn't inherited (`O_CLOEXEC`, and default security attributes on Windows), so a restarted copy can't keep it.
- A second instance that finds it held plans nothing: the planner returns `nullopt`, so no page and no start-up run.
- **K1** (the lock admits two holders) is killed.

### Others
- **W6:** paths come from `REX_PATHS().cache_root`, as agreed.
- **W9:** `setup.iss` always deletes `{localappdata}\EatLeadRecomp\cache`. In the SDK, only the shader storage lives under `cache_root`.
  The port also keeps `cache/eatlead_patch` there (quit menu data, see PR #4), so a reinstall must recreate it.

## Findings

**R1. High (integration): the stamp files don't match what the runtime reads.**
- The runtime side changed the contract at 03:26, three minutes after `780b9a4`. PR #12 never followed it:

| | Runtime side (feature/precompile-runtime) | PR #12 |
|-|-|-|
| `[prepared]` file | `<cache_root>/shaders/prepared.toml`, written only by preparation | `shaders/shaders.state`, alongside `[warm]` |
| `[warm]` file | `warm.toml`, written only by the runtime | `shaders.state` |
| `pipelines_usable` | one integer (`prepared["pipelines_usable"]`) | a table per render path |

- **As built, the runtime never finds the stamp.** `list_hash` reads as empty, and `pipelines_usable` as 0.
- So W7's rule degrades to "write `[warm]` whenever `total == 0`": exactly the misfire W7 fixed, now in the opposite direction.
- And `ColdReason` compares against an empty list hash.
- PR #12 also still carries its own `[warm]` model (`WarmStamp`, `ColdReasonFor`, `ShouldWriteWarm`, `SaveWarm`), which duplicates
  `precompile_model.*` on the runtime branch.
- **Fix:**
  - Write `[prepared]` to `prepared.toml`, with `version = 1` in its table.
  - Agree `pipelines_usable` with the runtime: either a scalar for the path in use, or a per-path table the runtime reads. The per-path
    table is more correct, so the runtime would change `precompile_model.cpp:85`.
  - Drop the `[warm]` half here.
  - Add a round-trip test that writes with this side's code and reads with the runtime's parser, once both are on one branch.

**R2. Low/Medium: after Skip, a detached job can still rename over the storage.**
- Skip sets `cancel` and moves on, and the game can start straight away. The job checks `cancel` *before* `WriteFileAtomic`, but nothing
  stops it once that check has passed.
- A Skip that lands during the final write lets the rename happen while the title is starting and the SDK may already have the file open.
  That's the very hazard W5 is about: on Linux the appends are lost, on Windows the rename fails.
- The window is small: Skip appears only after a 10 s stall, and the stall is usually a read, after which the job sees `cancel` before
  any rename.
- **Fix:** make cancel-and-commit atomic. Hold a small mutex from the cancel check through the rename, and have Skip take the same mutex
  to set `cancel`. Then no rename can follow a Skip.

**R3. Low: the backend comes from the platform, not the driver in use.**
- `ShaderPlanFor` picks D3D12 on Windows and Vulkan elsewhere.
- A Windows player on `gpu.driver=vulkan` gets a D3D12 `.xsh` written after every update. Their Vulkan `.xsh` is set aside as `.old`, and
  each later update replaces that `.old`, so the shaders they discovered in play are lost every second update. That costs pop-in, not
  saves.
- **Fix:** take the backend from the configured driver (or the SDK's `GetShaderStorageInfo()` once `73e5081` is pinned), and put it in
  the stamp.

**R4. Info:**
- **The constants** (`kFormats` versions and record sizes) should give way to `GetShaderStorageInfo()` once the pin includes `73e5081`
  (W3/W4). The table stays as the fallback.
- **A second instance** that doesn't get the lock still launches the game, and both SDKs append to the same storage. That's older than
  this PR, but the lock would be the natural place to warn.

## Verdict: PR #12 - **not yet: fix R1 first**
- The wizard side is sound on its own. It never traps the player, never deletes the player's cache data, stamps correctly after updates,
  and holds the W5 lock for the whole session. All 12 mutations are killed.
- **But the stamp contract with the runtime is broken (R1).** Merging both as they are gives a runtime that never sees preparation's stamp.
- R2 is worth fixing at the same time. R3 and R4 can follow.
