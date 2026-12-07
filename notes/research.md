# Prior art research (2026-12-07)

## Decision: build on ReXGlue SDK, not raw XenonRecomp
github.com/rexglue/rexglue-sdk. v0.13.1 was released 2026-12-05. BSD-3, with Xenia-derived portions.
- **Codegen:** `rexglue init` and `rexglue codegen`, manifest-driven. It does its own XEX decryption and decompression,
  millicode (save/restore helper) detection, `.pdata`, RTTI vtable scanning, generic jump-table reading, gap fill and setjmp/longjmp redirects.
- **Instructions:** all 65 opcodes that upstream XenonRecomp rejected for Eat Lead are in its dispatch table (checked against src/codegen/instruction_dispatch.cpp).
- **Runtime:** kernel/XAM/XBDM, a Xenia-derived Xenos PM4 command processor with D3D12 (Windows default) and Vulkan drivers,
  XMA via FFmpeg, SDL3 input.
  The game's statically linked D3D does NOT need to be hand-hooked UnleashedRecomp-style.
- **Hooks:** REX_HOOK, REX_DETOUR and mid-function hooks via weak symbols, which covers 60fps and bug-fix patches.
- **Frame-rate settings:** gpu.vsync, gpu.frame_limit and gpu.vblank_rate. Game logic timing is still per-title.
- **Toolchain:** Windows needs VS 2026 with clang-cl. Linux needs clang 20, lld 20 and libstdc++-13. This box only has clang 14.

## Other references
- sp00nznet/360tools is a ReXGlue playbook: a batch harness, stub templates, and auto-resolution of UnresolvedCall errors.
- Comparable ports on ReXGlue or XenonRecomp: Turok (2008), Naruto Rise of a Ninja, Dead Rising 2 Case Zero/West, CoD3, Simpsons Arcade.
  These are useful references for per-title stubs and for 60fps work.
- nx-mod/xenonrecomp-nx has extra instructions and a low-word jump-table fix. Not needed now that we use ReXGlue.
- xenia-canary/game-patches has no patch for Eat Lead (title ID 445007EB), so the 60fps work starts from scratch.

## Title
Title ID 445007EB, media ID 4B85F016, XEX version 6.

## 60fps
Rendering cost is not the concern on PC. What matters is whether Vicious Engine's simulation is tied to a 30Hz present interval.
Find the frame/timestep code before committing to an approach: variable dt is a config flip, fixed 30Hz needs interpolation hooks.

## PS3 version
Unverified whether its EBOOT keeps symbols. If it does, symbols could be cross-referenced to name Vicious Engine functions in the 360 binary.
That would help, but it is not required.
