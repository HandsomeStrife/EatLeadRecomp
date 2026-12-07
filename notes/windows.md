# Windows bring-up (Dan's PC, <windows-pc>): 2026-12-07

## Status: WORKING. The win-amd64 build runs on D3D12 and renders the title screen.
- The game boots through the logo FMVs to the **"Press the START button" title screen**, rendered by D3D12 on the
  NVIDIA GeForce RTX 4070 SUPER at 1920x1080. The background animates (the 50 s and 75 s captures differ).
- Screenshots (game window only): `notes/screens/shot-50s-window.png`, `notes/screens/shot-75s-window.png`.
  Full-desktop captures stay on the PC in `D:\matt-hazard\run\screens\` because they may show Dan's other windows.
- **The game is left running** on Dan's desktop (session 1, PID 8220, launched 17:52), at Dan's request, so he can try a controller.
- No reboot was done or needed. Dan OK'd building before the pending VS restart, and nothing failed.

## Relaunching the game
- Exe: `D:\matt-hazard\port\out\build\win-amd64\Release\eatlead.exe`
- Working dir: `D:\matt-hazard\port\out\build\win-amd64\Release` (the SDK DLLs are copied next to the exe)
- Args:
  `--title.game_root=D:\matt-hazard\game\disc --gpu.driver=d3d12 --app.user_root=D:\matt-hazard\run\user --app.cache_root=D:\matt-hazard\run\cache --app.log_root=D:\matt-hazard\run\logs`
- At the PC: run `powershell -ExecutionPolicy Bypass -File D:\matt-hazard\tmp\launch.ps1` (same exe and args), or run the exe with those args from that folder.
- Over SSH, onto Dan's desktop: `ssh <user>@<windows-pc> "schtasks /run /tn matt-hazard-launch"`.
  The task (interactive only, runs as dan) runs `launch.ps1` and leaves the game running. Stop the game with `taskkill /im eatlead.exe`.
- `D:\matt-hazard\tmp\run.ps1` is the timed variant: it launches the game, screenshots at 50 s and 75 s, then kills it.
  Its scheduled task was deleted, so it can't be re-run by accident.
- Logs, saves and shader cache go under `D:\matt-hazard\run\` (logs in `run\logs\eatlead_NNN.log`).

## Toolchain
- **VS Community 2022 (17.12) cannot be used.** ReXGlue v0.13.1 fails configure with `ReXGlue requires Clang 20 or newer`.
  VS 2022's optional Clang component is 19.x and isn't installed (adding it would modify VS 2022).
  Nothing called clang or clang-cl existed on the PC before this job.
- **Installed side by side: VS 2026 Build Tools 18.12** (`C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools`), via
  `winget install --id Microsoft.VisualStudio.BuildTools --exact` with override
  `--quiet --wait --norestart --nocache --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended --add Microsoft.VisualStudio.Component.VC.Llvm.Clang --add Microsoft.VisualStudio.Component.VC.Llvm.ClangToolset`.
  The SSH session has a full admin token, so no UAC prompt appeared. VS 2022 Community and VS 2019 Build Tools were not touched.
  The shared Visual Studio Installer app was updated, as any VS install does.
- The installer said "Restart your PC to finish installation", but vswhere reports `isComplete=1 isRebootRequired=0`.
  The pending file renames are VS temp/rollback cleanup plus pre-existing Office ClickToRun and font entries.
  **A restart is still pending on the PC.** It is harmless to the build, and Dan can do it whenever he likes.
- The compiler is VS 2026's bundled **clang 22.1.3** (the GNU-style `clang`/`clang++` driver that the `win-amd64` preset names, targeting MSVC).
  Also used: CMake 3.31.5 (system), Ninja from VS's CMake component, Windows SDK 10.0.22621.
- The PC has 28 hardware threads. Builds use -j12 to leave headroom.

## Build steps (on the PC)
`powershell -ExecutionPolicy Bypass -File D:\matt-hazard\tmp\build.ps1 [-Step sdk|port|all] [-Jobs 12]`
1. It enters the VS 18 dev shell (`Launch-VsDevShell.ps1 -Arch amd64 -HostArch amd64`).
2. SDK: `cmake --preset win-amd64`, then `cmake --build out/build/win-amd64 --config Release --target install` (Release only),
   in `D:\matt-hazard\tools\rexglue-sdk`. This registers the SDK in the CMake user package registry.
3. Game: `cmake --preset win-amd64`, then `cmake --build --preset win-amd64-release` in `D:\matt-hazard\port`.
   The build runs codegen itself with the same result as Linux: 142 files, only the known `sub_823E27A0` size warning. There are 0 compiler warnings.
   The exe is 16.7 MB.
- Logs: `D:\matt-hazard\tmp\{sdk,port}-{configure,build}.log`.

## Files on the PC (copied, nothing moved; this box stays the source of truth for port/)
- `D:\matt-hazard\game\disc`: 11,266 files, 5,885,225,735 bytes, an exact match. `default.xex` SHA-256 matches (DB6D54B1...8A66).
- `D:\matt-hazard\tools\rexglue-sdk`: v0.13.1 source with submodules. The `libmspack/cabextract` symlinks are unused by the build.
- `D:\matt-hazard\port`: manifest, CMake files, `src/`. Generated code is produced by the Windows build itself.
  **To pick up edits made on this box, re-copy `port/` (excluding generated/out/run) before rebuilding.**
- `D:\matt-hazard\tmp`: scripts (`build.ps1`, `launch.ps1`, `run.ps1`, plus inventory/verify helpers) and logs.

## Issues / observations
- Runtime log warnings, the same as on Linux: `XMA: Write to unknown register (0601)` at startup, and `__imp__NtCancelIoFile stub` after the first FMV.
  Neither stops the boot.
- `gamecontrollerdb.txt` is missing next to the exe (SDL warning). Standard XInput pads should still work through SDL,
  but if Dan's controller isn't recognised, drop SDL's `gamecontrollerdb.txt` there or try `--hid.drivers=xinput,sdl3`.
- Not yet tested: controller input past the title screen, audio output, saves, and a level loading.
- My first scheduled-task run failed (Last Result 1) because of a PowerShell parse error in `run.ps1` (`"$name:"`). It was fixed with `${name}`.

## Next steps
1. Dan tries a controller: press START and see whether the menus and a level load.
2. If input works, get into a level and look at frame pacing, which is the 30Hz/timestep question from research.md.
3. Optionally build the Debug SDK config too, for debugger-friendly builds.
