# Pipeline precompile: the interface between the SDK and the installer (2026-12-08)

The README row **No stutter on first play**: "graphics are prepared during install, so nothing pops in later".
This note fixes how the install wizard and the port drive the SDK's precompile, so the installer worker can build the wizard side from it.
**Design first.** The runtime side is now built (SDK `eatlead/pipeline-precompile` `9a2e43c` and later, port `feature/precompile-runtime`).
The changes made while building it are in **"Changes from the runtime implementation"** at the end; they win over the sections above.

Background:
- installer.md §10 is the original design: what ships, the `.xsh` recipes, `shaders.state` and the screen.
- shaders.md, "Pipeline precompile: runtime interface", covers the SDK branch `eatlead/pipeline-precompile` (`347fb9b`, `01b1ecd`):
  - background creation of the stored list
  - `GetPipelinePrecompileProgress()`, `OnPipelinePrecompileProgress()` and `ReleaseTitleHold()`
  - `gpu.xenos.precompile_hold_title`
  - the Windows timings

This note settles what those two left open. Where it differs from installer.md §10, this note wins.

## Answers in one table

| Question | Answer |
|-|-|
| Separate exe mode or in-process? | **In-process**, inside the normal launch of `eatlead.exe`, straight after the wizard's **Play**. No second process and no extra boot. A headless `--eatlead.precompile_only` mode is optional, for tests and the release check only (§2.3) |
| Who does what? | **Port, before `LaunchTitle`:** cache preparation, which is file I/O (`.xsh` rebuild, `.xpso` merge). **SDK, from `LaunchTitle`:** the compile, the progress and the title hold. **Port overlay:** the "Optimising shaders" screen, which polls the SDK each frame |
| Progress | Preparation: a job object like `InstallJob` (atomics plus a report). Compile: `GetPipelinePrecompileProgress()`, polled once per frame |
| Errors | Never fatal. The worst case is today's behaviour, pop-in. They are logged, counted in the report, and shown as one line at most (§7) |
| Cancel and resume | **Skip** releases the hold and creation goes on in the background. Closing the window quits as usual. Nothing needs saving to resume: the driver's own disk cache keeps what was compiled, and the next start redoes only the rest (§8) |
| Where the cache lives | `<cache_root>/shaders/`, which is `%LOCALAPPDATA%\EatLeadRecomp\cache\shaders\` on Windows. Shipped lists are in `<program>/data/shaders/` (§3) |
| A cache from an older build | `shaders.state` holds a **prepared** stamp. A different exe version, shipped-list hash or storage version means preparation runs again at the next start, before the title. An old-format player file is set aside, never silently lost (§9) |
| GPU or driver change | The same files stay valid; only the driver compile is cold. The **warm** stamp in `shaders.state` (adapter, driver version, render settings) no longer matches, so the screen shows with "Graphics card or driver changed" (§10) |
| First launch with no precompile | The hold and the 0.5 s safety net still apply. The game holds and shows the screen for whatever list the cache has. If preparation never ran, it runs at that start (§11) |

## 1. Facts this relies on (checked in code)
- **The wizard runs in-process.**
  - `port/launcher/ui/launcher.cpp`, `Main`: `app.Init()` comes first, so the window, D3D12 and ImGui are all up.
  - Then `RunStartupUpdates`, `CheckInstall` and `RunWizard`. That is the ImGui dialog, `WizardModel` plus `WizardDialog`.
  - Then `game_root` is set, followed by `app.LaunchTitle()` and `app.Run()`, in the same process.
- **The SDK creates the stored pipelines only when the title attaches.**
  - `XenosGraphicsDriverBase::AttachTitle` runs as part of `LaunchTitle`. It calls `InitializeShaderStorage(cache_root, title_id)`.
  - That reads `<cache_root>/shaders/shareable/445007EB.xsh` and `445007EB.<rtv|rov>.d3d12.xpso`.
  - There is no way to compile before the title attaches, and none is needed. With `precompile_hold_title`, `TitleState::Launch` parks the title's
    main thread on a "Title Launch Gate" thread until `kDone`, `ReleaseTitleHold()` or the timeout.
  - Meanwhile the window, the present thread and the ImGui overlays keep running.
  - This answers installer.md spike 10.5(1) differently from how it was posed: the backend isn't brought up before `LaunchTitle`. The title is
    launched and held instead, which gives the same player-visible result.
- **Every early exit releases the hold.**
  - Examples: no cache root, `store_shaders=false`, or a storage file that can't be opened. `InitializeShaderStorage` finishes the tracker on
    every return before queueing.
  - `DetachTitle` releases it too. So a broken cache can never leave the player stuck behind the screen.
- **A storage file with the wrong header is ignored and then rewritten.**
  - The header holds the magic, the API (`DXRT`/`DXRO`) and the version.
  - The player's own discovered pipelines in that file are lost, which is why preparation sets the file aside first (§9).
  - Records whose description hash doesn't verify are cut off at the first bad one.
- **Paths:**
  - `launcher::Configure` sets `cache_root` to `LauncherPaths::CacheRoot()`, which is `local_root/cache`:
    - Windows: `%LOCALAPPDATA%\EatLeadRecomp\cache`
    - Linux: `$XDG_CACHE_HOME/EatLeadRecomp/cache`
    - Portable: the SDK default under the exe folder
  - `IsAllowedUpdatePath` lets the updater write `data/shaders/...` and never `cache/`.

## 2. Where it runs

### 2.1 The flow
```
Main
  app.Init()                                   window, D3D12, ImGui
  RunStartupUpdates / CheckInstall
  RunWizard (when needed)
     ... Installing -> [Preparing shaders] -> Done ("Play")
  PrepareShaderCache() if the prepared stamp is stale    (§4; same code as the wizard page, no UI or a small one)
  decide cold or warm from shaders.state, set the reason          (§6)
  add the "Optimising shaders" overlay
  app.LaunchTitle()                            AttachTitle -> SDK translates and queues the stored list
                                               TitleState::Launch -> title held (precompile_hold_title=true)
  app.Run()                                    the overlay shows progress until kDone, Skip, or the 600 s timeout;
                                               then the title's main thread starts
  on kDone: write the warm stamp to shaders.state
```

### 2.2 The wizard pages
- **New page `kPreparingShaders`**, between `kInstalling` and `kDone`.
  - It goes where `OnJobEnded` and `AcceptProblems` now call `SetPage(kDone)`. A verify run (`BeginVerify`) goes through it too.
  - It runs `PrepareShaderCache` as a job. It takes 1-2 s, with a bar over shaders rebuilt and the list merged, and has no Cancel: it is too short to need one.
  - Then it moves to `kDone` by itself.
- **`kDone` keeps "Play".** The compile screen is not a wizard page, because the compile needs the title attached.
  - To the player it still reads as the install's last step: the same dialog frame and style, and the title "Optimising shaders for your graphics card".
  - It appears straight after Play, before any logo or sound. That matches README step 6: "It prepares the graphics once, then you're straight into the game".
- **Why not compile inside the wizard?** That would need either:
  - an SDK change to create pipelines without an attached title, which means a guest memory and title ID it doesn't have at that point; or
  - a second process.
  Holding the real launch gets the same result. The pipelines it creates are the ones the game then uses, so no work is thrown away.

### 2.3 Optional: a headless mode (tests and the release check, not for players)
`eatlead.exe --eatlead.precompile_only` runs as follows:
1. Normal startup without the wizard. It needs an installed game, or `--title.game_root`.
2. Preparation.
3. `LaunchTitle` with the hold on.
4. It waits for `kDone`, prints one result line (`precompile: <total> pipelines, <failed> failed, <ms> ms, storage version <n>`) and exits.
   The exit code is non-zero when `failed > 0` or the timeout was hit.

`TitleState::Unload` drops the launch gate before it terminates the title, so the guest never runs. It serves three uses:
- automated cold and warm timing on Dan's PC
- the release script's storage-version assertion (installer.md §10.2), which replaces `--print-shader-storage-version`
- an updater post-step, if one is ever wanted

Not needed for v1.

## 3. Files

| File | Where | Written by | Notes |
|-|-|-|-|
| `<program>/data/shaders/445007EB.rtv.d3d12.xpso`, `.rov.d3d12.xpso` (Vulkan: `.fbo.vk.xpso`, `.fsi.vk.xpso`) | install folder | the release / updater | Shipped pipeline lists. Hashes and render state only, no game bytes (decision 9) |
| `<program>/data/shaders/recipes.bin` | install folder | release / updater | Per-shader recipe: hash, type, dword count, source file ID and offset, VS XOR deltas (installer.md §10.2) |
| `<cache_root>/shaders/shareable/445007EB.xsh` | cache | preparation, then the SDK appends during play | Rebuilt from the player's disc. Never shipped and never uploaded |
| `<cache_root>/shaders/shareable/445007EB.<path>.d3d12.xpso` | cache | preparation (merge), then the SDK appends | The player's list: shipped ∪ discovered |
| `<cache_root>/shaders/shareable/*.old` | cache | preparation | A player file set aside because its version no longer matches. Kept for export or debugging; the next preparation deletes older `.old` files |
| `<cache_root>/shaders/shaders.state` | cache | port only | TOML: the two stamps below. The SDK never reads it |
| `<cache_root>/shaders/.prepare.lock` | cache | preparation | Exclusive lock while preparing (§4) |
| `<cache_root>/shaders/local/` | cache | reserved (SDK) | Host PSO blobs, if `ID3D12PipelineLibrary` is ever added (shaders.md 1.6) |

- The cache folder is disposable. Deleting it costs one cold start with the screen and nothing else. The uninstaller removes it.
  The "also delete saves" box doesn't apply, because these aren't saves.
- Preparation covers **both** D3D12 paths (`rtv` and `rov`), not only the configured one.
  - The SDK can pick a path other than the setting (for example, no ROV support), and the files are small (100-300 KB each).
  - So a later switch in the settings menu doesn't need a new preparation. It only gets the cold-compile screen.
  - Vulkan lists are prepared on Linux only.

### 3.1 `shaders.state`
```toml
version = 1

[prepared]                # what the files in shareable/ were prepared from
exe_version = "0.2.0"     # EATLEAD_VERSION
storage_version = 9       # the SDK's pipeline storage version (§9)
list_hash = "…"           # XXH3 of the shipped list files plus recipes.bin
game_manifest = "…"       # install.toml manifest_id: which disc files the .xsh was rebuilt from
shaders_rebuilt = 412     # recipes that rebuilt and hash-checked
shaders_dropped = 0       # recipes that failed (missing file, hash mismatch)
at = 2026-12-08T10:00:00Z

[warm]                    # what the driver compiled last time creation reached kDone
adapter = "NVIDIA GeForce RTX 4070 SUPER"
vendor_id = 0x10DE
device_id = 0x2783
driver_version = "32.0.15.6614"   # UMD version
render_path = "rtv"               # the path the SDK used, read from the xpso file it opened
resolution_scale = "2x2"
msaa = 1
exe_version = "0.2.0"
list_hash = "…"
pipelines = 3613
failed = 0
compile_ms = 370
at = 2026-12-08T10:00:05Z
```
- **`[prepared]`** is written at the end of a successful preparation.
- **`[warm]`** is written when the progress reaches `kDone` in this process, whether the title was still held or the player had skipped.
  - It is not written when `kDone` arrives with `pipelines_total == 0` while the prepared list isn't empty. That means the SDK couldn't use
    the storage (§7), and nothing was compiled.
  - A launch quit before `kDone` leaves the old `[warm]` in place, so the next start is still treated as cold.
- The file is written atomically (temp file plus rename). A missing or unreadable file means both stamps are stale.

## 4. Cache preparation (`PrepareShaderCache`)
**When.**
- The wizard's `kPreparingShaders` page, after an install or a verify.
- At every non-dev start, before `LaunchTitle`, **when `[prepared]` doesn't match** the running exe:
  - `exe_version`
  - `list_hash`
  - `storage_version`
  - `game_manifest`, from `install.toml`

  This covers updates without any updater hook: the updater restarts the new exe, and that exe sees the stale stamp.
- "Verify game files" forces it.

**Steps.** Each one is atomic, using a temp file plus rename.
1. Take `.prepare.lock`.
   - If another `eatlead.exe` holds it, skip preparation for this start and log it. That one is preparing, or is running the game and appending.
2. **`.xsh`.**
   - Rebuild every recipe shader from the installed game files (or the ISO in no-copy mode).
   - Check each one's XXH3-64 and drop any that fail.
   - Append the rebuilt shaders the file doesn't already have, and keep what the player's file has.
   - If the file's header version isn't the SDK's (`ShaderStoredHeader::kVersion`), set it aside as `.old` and start a new file.
3. **`.xpso`, for each path.**
   - Read the player's file. If its header (magic, API, version) matches the shipped list, merge: the union, deduplicated by description hash,
     with records that don't verify dropped.
   - If it doesn't match, set it aside as `.old` and copy the shipped list.
   - If the **shipped** list's version isn't the running SDK's, don't use it. Log an error, because the release check should have caught it.
     Keep the player's file as it is.
4. Write `[prepared]`. Release the lock.

**Progress.** A `ShaderPrepJob` with the same shape as `InstallJob`: a worker thread, atomics for `shaders_done/total` and `lists_done/total`, and a
`Report` with errors.
- The wizard page shows it.
- The startup path shows nothing unless it runs past 1 s. Then it shows "Preparing shaders…" in the overlay.

**Needs from the SDK.** The storage versions, to compare in step 3 and to stamp:
- the D3D12 pipeline version, `max(PipelineDescription::kVersion, DXBCShaderTranslator::Modification::kVersion)`
- the Vulkan one
- `ShaderStoredHeader::kVersion`

Today these are internal. **Add a small public getter** on the precompile branch, for example `rex::gpu::GetShaderStorageVersions()`, returning
the three `u32`s. Until then, the release script can check the header against a constant in the port, and preparation can trust the shipped
list's header.

## 5. The SDK settings the port sets
| Setting | Port default | Why |
|-|-|-|
| `gpu.xenos.precompile_hold_title` | `true` (`kTitleSettingDefaults`, once the pin includes the branch) | Needed for the screen and the safety net. The measured warm cost is 0.23-0.6 s of hold, under the logo the player would see anyway |
| `gpu.xenos.precompile_hold_timeout_s` | `600` | After 10 minutes the title starts regardless; creation goes on in the background |
| `gpu.xenos.async_pipeline_wait_ms` | `10` | Turns most late pipelines into a hitch of up to 10 ms rather than a missing object |
| `gpu.xenos.store_shaders` | `true` (SDK default) | Off means no storage, no hold and no screen. Leave it out of the settings menu |

## 6. The "Optimising shaders" screen (port overlay)
**Before `LaunchTitle`, decide `cold` and the reason by comparing `[warm]` with now.** The first rule that matches wins:

| Mismatch | Reason shown |
|-|-|
| no `[warm]` | "First launch" |
| `exe_version` or `list_hash` | "Game updated" |
| `vendor_id`/`device_id` | "New graphics card" |
| `driver_version` | "Graphics driver updated" |
| `render_path`, `resolution_scale`, `msaa` | "Graphics settings changed" |

- `render_path` is compared against the setting before the title starts, and confirmed afterwards from the progress.
- **Adapter and driver:**
  - The SDK chooses the adapter in `D3D12Provider::Initialize`: `EnumAdapters1` order, or `gpu.d3d12.adapter`.
  - It doesn't expose that adapter. **Add a getter** next to the storage versions: `IGraphicsSystem::GetHostGpuInfo()`, returning the name,
    vendor and device IDs, the UMD driver version (`CheckInterfaceSupport` on the adapter) and the LUID.
  - Until then the port can run the same `EnumAdapters1` walk itself. On a hybrid laptop that guess can be wrong, and the 0.5 s safety net
    below catches the result.
- **The overlay** is added before `LaunchTitle` in dev mode too, because `Main` only skips the wizard and preparation there. It draws when any of these holds, and only while `title_held` is true:
  - `cold`
  - `elapsed_ms > 500` and not `kDone` (the safety net: a driver cache wiped by Disk Cleanup or a reinstall with the same version)
  - the phase is still `kNotStarted` and `title_held` is true ("Preparing…", no bar, up to about 1 s)

  Each frame, it reads `p = GetPipelinePrecompileProgress()` and shows:
  - the title and the reason line
  - the bar, `p.pipelines_done / p.pipelines_total`
  - the time left, `elapsed_ms / done * (total - done)`, once `done >= 20`, rounded to 5 s
  - **Skip (some objects may appear late)** → `ReleaseTitleHold()`

  The overlay hides on `kDone` or when `title_held` goes false.
- **Frame rate of the screen.** With no guest frames, the present loop waits 100 ms per pass (`present_thread.cpp kFrameWaitMs`). The wizard
  measured 8-10 fps at that rate. That is enough for a bar, but clicks can be lost, so use the wizard's latched-click dialog (`ui/latched_dialog.*`)
  for Skip.
  - If that looks poor, a small SDK change could present at 30 fps while `title_held`. That is not required.
- **Input:** controller A or Enter for Skip, and Escape does the same. Closing the window quits the game normally.
- **Never a modal error dialog.** See §7.

## 7. Errors
| Where | What | Handling |
|-|-|-|
| Preparation | Lock held | Skip preparation this start, log it. Try again next start, since `[prepared]` stays stale |
| Preparation | A recipe's source file is missing, or the rebuilt hash doesn't match | Drop that shader and count it. Its pipelines are created lazily in play, as today. Log one line with the count. If **every** recipe fails, the game files are wrong: the wizard's verify will say so, so don't double-report |
| Preparation | I/O error, disk full | Leave the old files (writes are atomic), don't write `[prepared]`, log it. The game still launches with whatever list is there |
| Preparation | Shipped list version ≠ SDK version | Log an error (a release bug), keep the player's files. No screen reason |
| Compile | `pipelines_failed > 0` | Log a line with the count, no dialog. Those draws are skipped, exactly as when the same driver failure happens in play. Still write `[warm]`, with `failed` set |
| Compile | Hold timeout (600 s) | The title starts and creation goes on. Log it. `[warm]` is written when `kDone` comes later in play |
| SDK storage | Can't create or open the storage files | The SDK finishes the tracker, the title starts unheld, and the phase goes to `kDone` with total 0. The port logs that the cache is unusable and shows nothing |
| Any | The overlay sees `kNotStarted` for over 5 s while `title_held` | It can't happen by design (§1), but call `ReleaseTitleHold()` and log it, so a bug can't trap the player behind the screen |

- The wizard's `kPreparingShaders` page shows at most one line, for example "412 shaders prepared, 3 skipped (they'll load during play)".
- It never blocks **Next**.

## 8. Cancel, skip and resume
- **Skip** (the screen): `ReleaseTitleHold()`.
  - The game starts at once, and the rest is created in the background at normal priority. A draw that needs one waits up to 10 ms, then
    is skipped.
  - `[warm]` is written when `kDone` arrives during play.
  - If the player quits first, the next start is cold again, but the driver already has most pipelines, so the screen is short.
- **Closing the window** during the screen: a normal quit. `Unload` drops the launch gate, and the guest never runs.
- **Resume needs no state of ours.** The expensive part is the driver compile, and the driver's own disk cache keeps each finished pipeline.
  - On the next start the same list is created again. Done pipelines take about 0.1 ms each; the rest compile cold. The bar just moves faster
    at the start.
  - A crash mid-compile behaves the same way.
- **Preparation** has no Cancel, because it takes 1-2 s. If it's killed, every write is a temp file plus rename and `[prepared]` is written last,
  so the next start redoes it.
- The **wizard's own Cancel and Resume** (installing) are unchanged. Preparation only starts after the install job reaches `kDone`.

## 9. Invalidation: a cache from an older build
Three different things can go stale. Each has its own check:
1. **The files' format (the SDK storage version).**
   - An SDK update that bumps `PipelineDescription::kVersion` or the translator's `Modification::kVersion` makes the SDK ignore and then
     overwrite the player's `.xpso`.
   - Preparation runs first, because the exe version changed. It sets the old file aside as `.old`, and the new shipped list (regenerated by
     the release) replaces it.
   - Pipelines the player discovered in the old format are lost, unless the release's list tool converts them when the description layout is
     unchanged (installer.md §10.2). They come back as the player meets them again.
2. **The shipped list (a new release with more coverage).** `list_hash` changes, so preparation merges the new records in. The player's own
   records stay.
3. **The translated code (DXBC).**
   - Any SDK change to the translator changes the DXBC even when the storage version doesn't change, so the driver compile goes cold.
   - Covered by `[warm].exe_version`, which gives "Game updated" and the screen.
- **Release rule:** the release script asserts that the shipped list headers equal the built SDK's storage version (installer.md §7). It uses
  `--eatlead.precompile_only` or the getter in §4.

## 10. GPU, driver and settings changes
- **Nothing to prepare again.** The `.xsh` and `.xpso` don't depend on the host GPU.
  - Exception: the render path. ROV vs RTV is in the file name, and both are always prepared (§3).
- **Only the driver compile is cold.**
  - A `[warm]` mismatch gives the screen with "New graphics card" or "Graphics driver updated". Creation then recompiles the whole list.
  - The time depends on the GPU. On Dan's 4070S the full RTV list (3613 pipelines) took 1.15 s with the driver cache partly warm; a truly cold
    one is still unmeasured (shaders.md).
- **Settings that change translation:** `gpu.resolution_scale_x/y`, `gpu.d3d12.render_target_path`, MSAA.
  - They are `kRequiresRestart` already. The settings menu says "Changing this prepares shaders again on the next start".
  - The next start shows the screen with "Graphics settings changed".
- **A driver cache cleared without a version change** (Disk Cleanup, a DDU reinstall) can't be detected from the outside. The 0.5 s safety
  net in §6 catches it: the screen appears as soon as creation is visibly slow.

## 11. A first launch where precompile was skipped or never ran
| Case | What happens |
|-|-|
| The player pressed Skip on the first launch | As §8. The background creation may cause brief pop-in in the menus. The next start shows the screen again for whatever is still cold |
| The player closed the game during the screen | Next start: the same reason, a shorter compile |
| Preparation failed or was skipped (lock, I/O) | The SDK loads whatever list the cache has. That may be none on a first install, which means today's behaviour: pop-in, with pipelines discovered in play. The next start tries preparation again |
| Dev mode (`--title.game_root`, no wizard) | No preparation (the launcher is skipped entirely), but the hold and safety net still work on the dev cache. To test the real path in dev, run `--eatlead.precompile_only` with an installed game, or drop the shipped lists into the dev cache by hand |
| Portable zip | The same as an install; the cache is next to the exe |
| `store_shaders=false` | No storage, no hold, no screen. Nothing is stored or read |
| Linux, Vulkan | The same flow. Vulkan creates the stored list on the command-processor thread, so the progress arrives in larger steps; the hold and Skip work the same (shaders.md) |

## 12. What has to happen first, and who does it
| Step | Owner | Depends on |
|-|-|-|
| Review and merge `eatlead/pipeline-precompile` into fork `eatlead/main`, move the pin (and raise `EATLEAD_SDK_MIN_PATCHES`, PR #9) | manager | review |
| SDK getters: `GetShaderStorageVersions()`, `IGraphicsSystem::GetHostGpuInfo()` | shaders worker (me), on the same fork branch or a follow-up | — |
| `precompile_hold_title=true` in `kTitleSettingDefaults` | port | the pin |
| `pipeline_list.py`, recipes, the first shipped lists from Dan's play-test caches | shaders / tools | Dan's OK to copy `D:\matt-hazard\run\cache*` (the `.xsh` stays local) |
| `PrepareShaderCache`, `ShaderPrepJob`, `shaders.state`, the `kPreparingShaders` page | installer worker | recipes format |
| The "Optimising shaders" overlay, reasons, Skip | installer worker | the pin |
| `--eatlead.precompile_only` | either | the pin |

## 13. Tests for the wizard side
- **Unit (headless, `port/launcher/tests`):**
  - the stamp comparisons in §6 (each mismatch gives its reason, nothing stale gives warm);
  - preparation's merge, covering:
    - union and dedupe
    - a bad record cut off
    - a wrong-version player file set aside as `.old`
    - a wrong-version shipped list refused
    - a temp file left after a simulated kill
  - the `[warm]` write rules: not written before `kDone`, written after a Skip once `kDone` arrives.
  - **Mutation-test** the stamp comparisons and the "write `[warm]` only on `kDone`" rule. A wrong `[warm]` silently turns off the screen.
- **On Dan's PC, under the PC lock, with autoplay:**
  - a fresh install, giving the screen with "First launch", then a second start with no screen;
  - a scale change, giving "Graphics settings changed";
  - Skip at 10 %;
  - closing during the screen, then restarting;
  - each of these in `--eatlead.precompile_only` timing mode as well.
  - A truly cold driver cache needs Dan's OK, because clearing it is a system change.

## Open questions

### From the wizard side (matt-hazard-installer, 2026-12-08)
I read this note against `eatlead/pipeline-precompile` (01b1ecd) and the launcher on main (cceb996). Each item says what I've done on
`feature/precompile-wizard` so far. Items W1, W3 and W7 need an answer from the shaders side before the first release with shipped lists.

- **W1. `recipes.bin` has no format yet, so the `.xsh` rebuild can't be written against anything.**
  - I wrote the reader for a **proposal** (below) so the job and its tests are real. Change it if you like; only `core/shader_recipes.cpp` reads it.
  - Proposal, little-endian:
    - header: `'ELSR'`, `u32 version = 1`, `u32 path_count`, `u32 recipe_count`;
    - then `path_count` × (`u16 length`, UTF-8 disc path as in the disc manifest, `/` separated);
    - then `recipe_count` × (`u64 ucode_hash`, `u8 type` (0 VS, 1 PS), `u8 source` (0 disc file, 1 XEX image), `u16 delta_count`,
      `u32 dword_count`, `u32 path_index`, `u64 byte_offset`, `u32 reserved = 0`: 32 bytes, then `delta_count` × (`u32 dword_index`,
      `u32 xor`)).
  - Paths rather than manifest file IDs: the manifest has no stable numeric IDs, and the path is what `GameSource` reads by.
  - The XOR is applied to each dword exactly as stored (big-endian guest bytes). The result must match `ucode_hash` (XXH3-64 over those bytes,
    which is what the SDK checks when it reads the `.xsh`).
- **W2. Recipes that point into the decompressed XEX can't be rebuilt by the launcher core.**
  - The core is SDK-free on purpose: it builds and tests without the SDK. `rex/filesystem/xex.h` is SDK.
  - Options: the tool avoids XEX sources (the note found two pixel shaders there, and they'd just be created lazily), or the UI layer passes
    the core a callback that returns the XEX image.
  - **Done for now:** recipes with `source = 1` are dropped and counted, like any other failed recipe.
- **W3. Merging needs the size of a stored pipeline record, which is SDK-internal.**
  - `PipelineStoredDescription` has no `static_assert` on its size. I measured it:
    - Vulkan: 68 bytes, from this box's `445007EB.fbo.vk.xpso` (51 records, every hash verifies).
    - D3D12: 72 bytes, counted from the bit fields.
  - Please have `GetShaderStorageVersions()` return the record sizes too, or add `static_assert`s that a port test can mirror.
  - **Done for now:** the port has a table of known sizes. A shipped list whose first record doesn't verify at that size is refused, and the
    player's file is kept.
- **W4. Header details the note leaves out.**
  - The version in both headers is **big-endian** (`be_u32`); the magic and API are native. The port reads them that way.
  - The **`.xsh` version differs per backend**: D3D12 `0x20201219`, Vulkan `0x20261017`. Both backends use the same `445007EB.xsh` name.
    - So one file can't serve both. Preparation writes the `.xsh` for the backend in use: D3D12 on Windows, Vulkan on Linux.
    - Switching backends makes the SDK drop the file, and preparation sets it aside the next time it runs.
  - The D3D12 pipeline storage version on the pin is `max(0x20210425, 0x20261127) = 0x20261127`. The port carries it as a constant until
    the getter exists.
    - A stale constant can't lose the player's discoveries: a set-aside file is kept as `.old`.
    - It would make preparation refuse a correct shipped list, which costs pop-in, not data. W3's getter removes the constant.
- **W5. `.prepare.lock` has to be an OS lock held for the whole session, not just while preparing.**
  - The SDK appends to `.xsh` and `.xpso` all through play.
  - If a second `eatlead.exe` prepares meanwhile, its rename over those files has two outcomes:
    - Linux: the rename succeeds, and the running game's appends go to the unlinked file and are lost.
    - Windows: the rename fails.
  - A lock that is only an existing file goes stale after a crash.
  - **Done:** `LockFileEx` on Windows and `flock` on Linux. `Main` takes the lock after the update check and before the wizard, and holds
    it until the process exits, so the OS releases it on a crash too. A second instance that finds it held skips preparation and logs that.
- **W6. Portable mode doesn't set `cache_root`.**
  - `launcher::Configure` returns early, so the SDK default applies. Preparation computed from `LauncherPaths::CacheRoot()` could write a
    folder the SDK never reads.
  - **Done:** preparation uses `REX_PATHS().cache_root.Get()` at run time, which is what `AttachTitle` passes to the SDK.
- **W7. The `[warm]` rule "`pipelines_total == 0` with a non-empty list means the storage is unusable" misfires.**
  - The SDK leaves out of `pipelines_total` every stored pipeline whose VS or PS isn't in the `.xsh` (`pipeline_cache.cpp`, the `continue`s
    before `BeginCreating`).
  - So a player whose recipes all failed has `total == 0` every launch, `[warm]` is never written, and every start is "cold". That costs only
    a flash of the screen, but it is wrong, and it hides the real failure.
  - **Done:** preparation stamps `[prepared].pipelines_usable`: records whose shaders are all in the prepared `.xsh`. The warm rule compares
    `total == 0` against `pipelines_usable > 0`, not against the list size.
    - The SDK also creates pipelines the player discovered, whose shaders came from play, so `usable` counts those too.
- **W8. "No Cancel, it takes 1-2 s" can trap the player.**
  - No-copy mode reads recipes out of an ISO, which may be on a USB or network drive. A stalled read means a page with no way forward.
  - **Done:**
    - Quit works throughout.
    - **Skip** appears after 10 s and goes to Done.
    - A skipped job commits nothing after that point: every write checks the cancel flag before its rename.
    - `[prepared]` stays stale, so the next start tries again.
- **W9. The uninstaller doesn't remove the cache today.**
  - §3 says it does, but `setup.iss` deletes `%LOCALAPPDATA%\EatLeadRecomp` only when the player says yes to deleting saves.
  - **Done:** `cache\` is now always removed, because it is disposable.
- **W10. Startup preparation can't use the overlay.**
  - Before `LaunchTitle` nothing has called `app.Run()`, so overlays aren't drawn by the game loop yet.
  - **Done:** the launcher runs its own `RunFrame` loop, as the updater's dialog does. It shows a small "Preparing shaders" dialog only once
    the job is past 1 s, and Skip after 10 s. The in-game overlay is yours.
  - For it, `core/shader_state.h` has `ColdReason(warm, now)`, `ShouldWriteWarm(...)` and `SaveWarm(...)`. Those are the stamp rules from §3.1
    and §6, mutation-tested.
- **W11. Small choices I made where the note was open:**
  - **`.old` files:** one per file name. A newer set-aside file replaces the older one.
  - **Failed recipes:** dropped recipes (even all of them) still write `[prepared]`, so they aren't retried every start. An I/O error writes
    nothing. "Verify game files" forces a rerun.
  - **Shipped lists:** `list_hash` is XXH3-64 over the shipped files in name order, each as its name, size and bytes, with `recipes.bin`
    included.
  - **Which lists are merged:** every shipped `*.xpso` whose header matches a known format, whatever the platform. The files are small, and
    the release decides which lists ship.

### Answers from the runtime side (matt-hazard-shaders, 2026-12-08)
- **W1 (recipe format):** your proposal is accepted as `recipes.bin` version 1, unchanged. Paths rather than IDs are right. The list tool
  (`pipeline_list.py`, not written yet) will write exactly that layout, and a round-trip test against `core/shader_recipes.cpp` will be part of it.
- **W2 (XEX sources):** keep dropping `source = 1`. The tool will not emit XEX recipes for now. Those few shaders are created lazily, as today.
  The field stays in the format so a later UI-layer callback can add them without a version change.
- **W3 (record size):** done in the SDK (`73e5081`). `ShaderStorageInfo::pipeline_record_size` gives the bytes per `.xpso` record, including the 8-byte
  description hash: 72 on D3D12, 68 on Vulkan, which matches your measurements. Keep your table only as a fallback for an SDK without the
  field (the value is 0 there).
- **W4:** agreed on all points. `GetShaderStorageInfo()` returns the versions **of the selected driver**: the `.xsh` version differs per
  backend, as you found. Preparation should take `pipeline_version`, `shader_version` and `pipeline_record_size` from it once the pin
  includes `73e5081`, and drop the constants.
- **W5 (session lock), and how it affects the overlay:** agreed. The runtime doesn't take the lock and doesn't need it.
  - It writes only `warm.toml`, atomically, once per launch at `kDone`.
  - A second instance that skipped preparation because the lock was held still shows the screen and may write `warm.toml`. That is harmless:
    it is the same machine and driver, so both instances write the same stamp.
  - The runtime never touches `.xsh`, `.xpso` or `prepared.toml`.
- **W10 (the launcher's own dialog at startup), and how it affects the overlay:** agreed. The two never overlap.
  - Your "Preparing shaders" dialog runs in its own `RunFrame` loop **before** `LaunchTitle`, and must be removed before `LaunchTitle`,
    which happens when its scope guard ends.
  - The runtime's screen is created right **after** `LaunchTitle`, by `PrecompileRuntime` in `Main`.
  - Both derive from `LatchedDialog` and use `BeginPanel` and `Heading`, so they look like one sequence.
  - If you skip preparation after 10 s, the screen that follows still works: it compiles whatever list is on disk.
- **W6, W8, W9:** agreed, nothing to change on the runtime side. For W6, the runtime also reads `REX_PATHS().cache_root` at run time.
- **W11:** all four choices are fine.
  - The runtime compares `list_hash` only as an opaque string, so your definition (XXH3-64 over name, size and bytes, in name order) is the
    one that counts.
  - Writing `[prepared]` after dropped recipes is right. Together with W7's `pipelines_usable`, a player whose recipes all fail is warm on
    the second start, not cold forever.
- **W7:** agreed, and implemented your way. `warm.toml` is written at `kDone` when `total > 0`, or when `total == 0` and the prepared
  `pipelines_usable` is 0 or missing. It is not written when `total == 0` but `pipelines_usable > 0`, because then the storage was unusable.

## Changes from the runtime implementation (feature/precompile-runtime, 2026-12-08)
These replace the parts of §2, §3.1, §4 and §6 they mention.
1. **`shaders.state` is two files, one per writer.**
   - `<cache_root>/shaders/prepared.toml` holds the `[prepared]` table. Only preparation (the wizard side) writes it.
   - `<cache_root>/shaders/warm.toml` holds the `[warm]` table. Only the runtime writes it.
   - Two parallel branches would otherwise each read-modify-write the same file. Neither side needs the other's table except for:
     - the runtime reads `[prepared].list_hash` (a string) and `[prepared].pipelines_usable` (an integer);
     - preparation never reads `warm.toml`.
   - Each file carries its own `version = 1` inside its table. Atomic writes as before.
2. **The cold/warm decision happens right after `LaunchTitle`, not before.**
   - After `LaunchTitle` the title is attached (and held), so the SDK reports the render path it actually chose:
     `GetShaderStorageInfo().pipeline_storage_kind`. That removes any guessing from settings.
   - `[warm].render_path` stores that kind: `rtv.d3d12`, `rov.d3d12`, `fbo.vk` or `fsi.vk`.
   - The screen doesn't need the decision before then, because nothing draws between `LaunchTitle` and the first `Run` frame.
3. **MSAA:** the only host-side MSAA setting is `gpu.xenos.native_2x_msaa` (a bool), since the game chooses MSAA itself. `[warm].msaa`
   became `native_2x_msaa = true|false`.
4. **When the screen shows:** while the title is held and creation isn't done, and either the cache is cold or 500 ms have passed since
   `LaunchTitle`.
   - The "Preparing…" state (phase `kNotStarted` or `kTranslating`) is drawn only under that same rule, so a warm start shows nothing,
     not a one-frame flash.
   - The screen closes for good as soon as the title isn't held: done, Skip, or the SDK's timeout.
5. **The SDK getters as built** (public, `include/rex/gpu/graphics_system.h`; the structs are in `pipeline_precompile.h`):
   - `IGraphicsSystem::GetHostGpuInfo()` returns `api`, `adapter_name`, `vendor_id`, `device_id` and `driver_version`.
     - On D3D12 the driver version is the DXGI user-mode driver version, `a.b.c.d`.
     - On Vulkan it is `driverVersion`, decoded per vendor.
     - It is valid after `app.Init()`.
   - `IGraphicsSystem::GetShaderStorageInfo()` returns `pipeline_version`, `shader_version` and `pipeline_record_size`, valid after
     `app.Init()`, plus `pipeline_storage_kind` once a title has attached.
6. **Where the runtime lives:**
   - `port/launcher/core/precompile_model.*`: the decisions, headless and unit-tested.
   - `port/launcher/ui/precompile_screen.*`: the `PrecompileRuntime` that `Main` creates right after `LaunchTitle`, in dev mode too. It holds
     the screen dialog and a watcher thread.
   - The watcher releases a hold stuck at `kNotStarted` after 5 s, and writes `warm.toml` at `kDone`, even after Skip.
   - **Skip:** the button, Enter, Escape or pad A.
   - `gpu.xenos.precompile_hold_title=true` is in `kTitleSettingDefaults`.
7. **The storage kind arrives a moment after `LaunchTitle`, not at it** (SDK `202ead1`).
   - The SDK publishes `pipeline_storage_kind` through the precompile tracker when the stored list starts loading (`kTranslating`).
   - The first version read it from the render-target cache, which the GPU thread creates. Right after `LaunchTitle` that was missing
     in four of six Windows launches, and the read was a data race.
   - The runtime's watcher thread now makes the cold/warm decision as soon as the kind appears, typically within tens of ms. Until then the
     screen counts the launch as warm, so it only shows by the 0.5 s rule.
8. **The screen never asks for exclusive input.** This works around an SDK deadlock, and is not a design choice.
   - `InputSystem::GetState` on a guest thread holds the input lock while it waits for the UI thread (`RunOnUIThread` in
     `GetDeviceRevision`).
   - The UI thread's `SyncOverlayBlock` → `ReleaseUIBlock` takes the same lock.
   - So an exclusive dialog that closes while the guest polls its first pad state freezes the game. That happened on 3 of 3 Windows cold
     launches and about 2 of 12 Linux ones, and it was caught under gdb.
   - The title is held while the screen shows, so there is nothing to block.
   - **Any other exclusive overlay that opens or closes while the game polls input can hit the same deadlock.** Worth an SDK fix.
9. **The hold-start race:** the SDK sets `title_held` only once its launch-gate thread waits. So "not held" closes the screen only after a
   hold has been seen, or after 2 s.

## Runtime test results (2026-12-08)
- **Unit:** 12 `precompile_*` tests in `port/launcher/tests`, 91 launcher tests in all.
  - **Mutation-checked:** dropping each reason, the 0.5 s safety net, closing on release, the hold-start grace, the stuck-hold release, and
    both warm-write rules each turn a test red.
  - The tracker's storage kind is checked too, by the SDK tracker checks in the scratchpad.
- **Linux, Vulkan on RADV (headless Xvfb, 51-pipeline list):**
  - first launch: screen with "First launch", then `warm.toml`;
  - second launch: warm, no screen;
  - edited driver version: "Graphics driver updated";
  - debug Skip at 200 ms: the title starts, and `warm.toml` is written later;
  - `store_shaders=false`: nothing;
  - hold off: no screen, `warm.toml` written.
  - After the fix: ten first launches and six under gdb, all running and quitting normally.
- **Windows, D3D12, RTX 4070 SUPER, driver 32.0.15.9186 (under the PC lock, the game quits 15 s after the menu):**

  | Run | Reason | Screen | Hold | Creation (3618) | Exit |
  |-|-|-|-|-|-|
  | rt-first (fresh cache, no `warm.toml`) | First launch | shown | 239 ms | 113 ms | 0 |
  | rt-warm | warm | no | 236 ms | 111 ms | 0 |
  | rt-driver (stamp edited) | Graphics driver updated | shown | 232 ms | 106 ms | 0 |
  | rt-skip (debug Skip after 150 ms) | First launch | shown, skipped at 3519 of 3618 | 233 ms | 111 ms (finished in play) | 0 |
  | rt-cold5x (scale 5x) | First launch | shown | 239 ms | 111 ms | 0 |
  | rt-warm5x | warm | no | 237 ms | 109 ms | 0 |

  - The getters report `rtv.d3d12`, storage version `20261127`, 72-byte records and shader version `20201219`.
  - The driver version comes from DXGI.
  - An earlier run whose creation took 756 ms was captured mid-screen: "First launch", the bar at 18 % then 66 %, "664 of 3618 · About
    5 s left" and Skip, all drawn correctly over D3D12.
  - **The driver's own cache was warm in every run**, even at 5x, so creation took about 110 ms. A truly cold driver compile (a clean NVIDIA
    cache) is still unmeasured: clearing that cache is a system change.
  - With a warm driver cache, a "cold" stamp shows the screen for about 60 ms, which is about one frame at the screen's update rate. If
    that reads as a flicker, a short minimum delay for cold launches is a one-line change in `EvaluateScreen`.
