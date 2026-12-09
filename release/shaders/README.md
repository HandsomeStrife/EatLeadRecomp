# Shipped pipeline lists and shader recipes

`release.ps1` copies these into the release as `data\shaders\`. The install wizard's "Preparing shaders" page merges the lists into
the player's shader cache and rebuilds the shader microcode from the player's own disc by recipe. The runtime's "Optimising shaders"
screen then has the driver compile every listed pipeline before the game starts (notes/precompile-interface.md).

| File | What it is | Contents |
|-|-|-|
| `445007EB.rtv.d3d12.xpso` | D3D12 pipelines, host render targets (the shipping path) | 4594 pipeline descriptions |
| `445007EB.rov.d3d12.xpso` | D3D12 pipelines, `render_target_path=rov` | 838 |
| `445007EB.fbo.vk.xpso` | Vulkan pipelines (Linux) | 77 |
| `recipes.bin` | where each of their shaders lies in the game files (`ELSR` v1) | 572 recipes |

**What may ship** (installer.md, Dan's decision 9): pipeline descriptions (hashes and render state) and recipes (a disc path, a byte
offset, a size, and for vertex shaders the XOR of the few dwords the game patches at load). **Never** shader microcode (`.xsh`):
these files hold none, and the release audit proves it.
- `audit-stage --game` reads every file back exactly.
- It refuses deltas that could carry microcode (review RS1). Over a run of zeros a delta *is* the microcode dword, so it refuses:
  - deltas on a pixel shader;
  - more than 32 deltas in a recipe, or deltas in more than a quarter of its dwords (today's maximum is 20, or 22%);
  - more than one delta on a dword (indices must be strictly increasing), or a delta of zero (review RS4: pairs on one dword
    could carry any data and still cancel out);
  - a recipe for a shader no shipped pipeline uses;
  - a recipe whose type isn't the slot the lists use its shader in (vertex or pixel, never both), so the pixel rule can't be
    dodged by relabelling (RS4);
  - a recipe that points at a run of zeros.
  The first three are in `ParseRecipes`, so the wizard refuses such a file too, and the generator never writes one. A shader the
  generator could only place past these limits is dropped with its pipelines and counted as "over the delta limits" (RS5).
- It rebuilds each recipe from the disc and refuses any staged file that contains a 32-byte run of any of those shaders.
- It refuses any `.xsh`.
- **Its limit (review RS3):** the scan only knows the shaders the recipes rebuild. Microcode of a shader the generator couldn't place
  wouldn't be found in a staged file. Today nothing else can carry it: `.xsh` files are refused, and `data/shaders` may hold only the
  lists and `recipes.bin`. Anything else derived from the game that is ever staged needs its own check (`AuditShippedShaders`).

## Regenerating
After a play-test round (more coverage), or when the SDK's pipeline storage version changes. `release.ps1` stops on a version
mismatch, so a stale list can't ship.
1. Collect the play-test caches, every `445007EB*.xpso` and `445007EB.xsh` under the players' `cache\shaders\shareable`. On Dan's PC
   that is `D:\matt-hazard\run\**`; on Linux it is the headless runs' caches.
   - The `.xsh` files are game microcode. They stay on the machine that builds the lists and are never committed.
2. Run:
   ```
   eatlead-disc-tool shader-lists release/shaders <game disc folder or ISO> <cache folder>...
   ```
   It merges the lists per format and uses only those at the version the port expects (`KnownListFormats`). It finds every shader in
   the game files (XEX excluded), rebuilds and hash-checks each recipe, and keeps only the pipelines whose shaders all have one.
3. Check, then commit the four files:
   ```
   eatlead-disc-tool audit-stage <a folder holding data/shaders/...> --game <disc>
   ```

**Built 2026-12-08** from 183 lists (41 RTV, 9 ROV and 133 Vulkan, from Dan's Windows play-tests and the Linux headless runs) and their
`.xsh` files. The lists name 577 shaders: 573 were found in the game files (572 of them used by a shipped
pipeline), and 4 are in no game file (probably the XEX). 13 RTV, 6 ROV and 13
Vulkan pipelines are left out for want of a recipe; the SDK creates those during play, as before.
