# Eat Lead: The Return of Matt Hazard: native PC port

An unofficial native Windows port of the Xbox 360 game *Eat Lead: The Return of Matt Hazard*
(Vicious Cycle, 2009). It is built by statically recompiling the original game's code with the
[ReXGlue SDK](https://github.com/rexglue/rexglue-sdk). No emulator is involved.

**This repository contains no game code or data.** You must supply your own retail Xbox 360 disc
(Title ID `445007EB`, USA/Europe). The recompiled C++ is generated locally from your own `default.xex`
at build time and must never be committed or redistributed.

## Status
- Boots, plays with a controller, with sound, music and cutscenes working (Windows, D3D12).
- 60fps mode via the engine's own 60Hz path (`eatlead.fps = 60`, the default; `30` for the original behaviour).
- In progress: Quit Game menu option, keyboard + mouse mode, quality-of-life features and an HD/4K quality pass.
  See [notes/roadmap.md](notes/roadmap.md).

## Layout
| Path | What |
|-|-|
| `port/` | The ReXGlue project: manifest, CMake build, and our hooks and settings in `port/src/` |
| `notes/` | Reverse-engineering notes and design docs, one per feature area |
| `game/disc/` | *(not in git)* Your extracted disc |
| `tools/` | *(not in git)* Third-party checkouts: the ReXGlue SDK, extract-xiso and others |

## Building
1. **Extract your disc** to `game/disc/`, so that `game/disc/default.xex` exists. For example, use
   [extract-xiso](https://github.com/XboxDev/extract-xiso): `extract-xiso -x <your.iso> -d game/disc`.
2. **Build and install the ReXGlue SDK v0.13.1** into `tools/rexglue-sdk`, as described in the SDK's getting-started guide.
   - Windows: Visual Studio 2026 (Build Tools are enough) with the C++ workload and the Clang components.
   - Linux: clang-20, lld-20 and libstdc++-13.
3. **Build the port:**
   ```
   cd port
   cmake --preset win-amd64        # or linux-amd64
   cmake --build --preset win-amd64-release
   ```
   The build runs `rexglue codegen` against your XEX first.

Machine-specific details and the exact commands used so far are in [notes/windows.md](notes/windows.md)
and [notes/codegen.md](notes/codegen.md).

## Settings
Settings go on the command line (`--name=value`) or in `eatlead.toml` next to the exe.
| Setting | Default | Meaning |
|-|-|-|
| `eatlead.fps` | `60` | `60` or `30` |
| `eatlead.log_frame_stats` | `false` | Log ticks/frame, present interval and fps about once a second |
| `gpu.d3d12.render_target_path` | | `rov` fixes the decal flicker on NVIDIA (see notes/graphics.md) |

## Legal
This is a fan project for preservation and personal use. It is not affiliated with or endorsed by
Vicious Cycle, D3Publisher or Microsoft. All trademarks belong to their owners.
