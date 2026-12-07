# ReXGlue codegen + Linux dev build (2026-12-07)

## Result
- `rexglue codegen` is **clean on the first run with an empty manifest**: 0 UnresolvedCall, 0 millicode errors, 0 unimplemented instructions.
  It writes 14,790 functions (142 files, 71 MB) in about 6.5 s.
- The Linux Release build compiles and links with 0 warnings (75 steps, 155 s at -j4).
- **First boot works** headless (Xvfb, SDL dummy audio). The game plays the intro FMVs (Legal, D3, VCS/VE, Dolby),
  streams `Sounds/eng/*.str`, then loops front-end/attract states (rich presence contexts 7/3/5/8 with video playback)
  for the full 5-minute run with no crash. The Vulkan run on the real GPU (RADV) is also stable for 75 s,
  but under Xvfb it cannot present (no DRI3), so no picture has been seen yet.

## Manual manifest fixes
None so far. `port/eatlead_manifest.toml` is exactly what `rexglue init` wrote.

## Toolchain (what was done on this box)
- The prebuilt `rexglue-sdk-0.13.1-linux-amd64` release does NOT run on Ubuntu 22.04 (it needs glibc 2.38 and GLIBCXX_3.4.32; the box has glibc 2.35).
  It is kept in `tools/rexglue-prebuilt/` only for reference.
- apt (additive): apt.llvm.org `llvm-toolchain-jammy-20` (clang-20, lld-20) and the `ppa:ubuntu-toolchain-r/test` PPA (g++-13, libstdc++-13-dev),
  plus libgtk-3-dev, libx11-xcb-dev, libwayland-bin, wayland-protocols, libpipewire-0.3-dev. Nothing was removed.
  Default `clang` (14) and `gcc` (11) alternatives are unchanged.
  Side effect: g++-13 from the PPA pulled the runtime `libstdc++6`/`libgcc-s1` (and the other gcc runtime libraries) up to the PPA's gcc-16 build. These are ABI backward compatible.
- CMake 3.25+ is required but the system has 3.22. CMake 3.31 is in a venv at `tools/cmake-venv/` (prepend `tools/cmake-venv/bin` to PATH).
- SDK built from `tools/rexglue-sdk` (v0.13.1, submodules initialised):
  `cmake --preset linux-amd64 -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 -DREXGLUE_GCC_INSTALL_DIR=/usr/lib/gcc/x86_64-linux-gnu/13`,
  then `cmake --build out/build/linux-amd64 --config Release --target install -j8`.
  It installs to `tools/rexglue-sdk/out/install/linux-amd64` and registers in the CMake user package registry. **Only the Release config is built.**
  The Debug SDK libraries are not built, so use the `linux-amd64-release` project preset (or build the SDK's Debug config first).

## Project
- `port/` was created with `rexglue init --project-name eatlead --xex-path game/disc/default.xex --game-root game/disc --project-root port`.
  The manifest points at `../game/disc` with relative paths. Nothing was copied, and the disc was verified unmodified after every run (`find -newer` stamp).
- Build: `cd port && cmake --preset linux-amd64 && cmake --build --preset linux-amd64-release -j4`. The build re-runs codegen when it is stale.
- `port/.gitignore` excludes `generated/`, `out/`, `run/` and the logs.
- Boot command used (logs and saves go to `port/run/`):
  ```
  cd port/out/build/linux-amd64/Release
  SDL_AUDIODRIVER=dummy xvfb-run -a -s '-screen 0 1280x720x24' timeout -s INT 300 ./eatlead \
    --title.game_root=/srv/apps/matt-hazard/game/disc --gpu.driver=null --kernel.headless=true --log.level=debug \
    --app.user_root=$PWD/../../../../run/user --app.cache_root=$PWD/../../../../run/cache --app.log_root=$PWD/../../../../run/logs
  ```
  `apu.driver=none` and `SDL_VIDEODRIVER=dummy` both fail: a TitleApp requires audio and a real window.
  Put `timeout` on the game, not on xvfb-run. Killing X first makes the shutdown path segfault in
  `xam::AllocHeapBlock` via `XamLoaderTerminateTitle`. That is an SDK shutdown bug, not a game bug, and it misled my first read.

## Analysis checks behind "clean"
- **Jump tables:** codegen found 75. All 107 remaining `bctr`s are emitted as indirect tail calls.
  I reviewed the 44 that sit near `lwzx`/`cmplwi`: every one is a vtable or callback-pointer call, so no switch tables were missed
  (`tools/scripts/tail_bctr.py`).
- **setjmp/longjmp: none found, so none configured.** The RtlUnwind lead is dead: its only caller is `sub_823AAA20`,
  a `RtlUnwind(r3, r4, 0, 0)` wrapper that nothing calls or references. Its address appears only in its own `.pdata` entry (0x8208BEA8).
  Scans for setjmp/longjmp-shaped routines (r1/r31/f31 saved or loaded through r3, or >=12 non-volatiles saved through one base register)
  found nothing (`tools/scripts/find_setjmp*.py`), and the image has no libpng/libjpeg/Lua strings.
  If a crash ever looks like a longjmp, revisit this.
- **Size warning only:** `sub_823E27A0` (in `.embsec`) generates 1.77 MB of C++, over `max_file_size_bytes`, so it gets its own file.
  It is real code (a large unrolled VMX routine, probably a codec), not data misread as code. It compiles fine.
- The 360tools UnresolvedCall auto-resolver was not needed.

## Runtime notes from the boot logs
- `__imp__NtCancelIoFile stub` is called at the end of each FMV. It is harmless so far.
- `XMA: Write to unknown register (0601)` at startup.
- `'D:\...' is not on mount '\Device\Harddisk0\Partition1'` is debug noise from mount probing. The files still load.
- No title-specific stubs or hooks were written. `src/eatlead_hooks.cpp` is still the template.

## Next steps
1. See a picture: run with `gpu.driver=vulkan` on a real X/Wayland session (or Xvfb with DRI3, or llvmpipe via `gpu.vulkan_device=1` for a slow look),
   and check whether the front end renders and responds to input. The attract loop suggests it is waiting at "press start".
2. Build the Windows target (`win-amd64` preset, VS 2026 clang-cl, D3D12) from the same manifest. Codegen output is platform independent.
3. Drive input (SDL virtual pad, or a hook) to get past the title screen and into a level. Then start on the 30Hz/timestep investigation from research.md.
