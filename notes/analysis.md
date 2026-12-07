# Eat Lead (X360) native port: analysis notes

Source: own retail disc, `Eat Lead - The Return of Matt Hazard (USA, Europe)`, XGD2.
Game files are extracted to `game/disc/` and must never be committed or redistributed.
The same applies to `recomp/image.bin` and the generated `recomp/ppc/`.

## Executable
- `default.xex`: retail XEX2, encrypted and LZX-compressed. XenonUtils loads it fine.
- Image base 0x82000000, size 0x690000, entry point 0x82269C10.
- `.text` 0x82090000 (0x32434C) plus 8 `.embsec_*` code sections (0x823B4400-0x8240D4C8).
- Engine: Vicious Cycle "ViciousEngine v2" (pdb path `c:\depot\ViciousEngine\v2\EatLead\...\gGame.pdb`), FinalDVD build.
- No title update / XEXP is needed.

## Register save/restore helpers (byte-pattern search)
| helper | address |
|-|-|
| __savegprlr_14 | 0x822DD1C0 |
| __restgprlr_14 | 0x822DD210 |
| __savefpr_14 | 0x822DF2A0 |
| __restfpr_14 | 0x822DF2EC |
| __savevmx_14 | 0x822DF340 |
| __restvmx_14 | 0x822DF5D8 |
| __savevmx_64 | 0x822DF3D4 |
| __restvmx_64 | 0x822DF66C |

setjmp/longjmp are not located yet. `RtlUnwind` is imported, so start from its callers.

## Imports (~150)
- Kernel: threads, events, semaphores, critical sections, TLS, Nt* file IO, virtual and physical memory.
- Video: the full `Vd*` set. D3D is statically linked, so rendering goes through raw Xenos ring buffers.
  The UnleashedRecomp approach is to hook the D3D device functions in the binary rather than emulate the GPU.
- Audio: XAudio render driver plus XMACreateContext. Sound data is XMA.
- XAM: input, content (saves), sign-in, message box UI, achievements enumerator.
- No networking imports.

## Media
- FMV: `Movies/*.wmv` (WMV, so FFmpeg decodes it directly).

## First XenonRecomp pass (upstream main)
- Recompiles in about 1s and produces 67 MB of C++ across 91 files.
- 10.7k "Unrecognized instruction" warnings from a few dozen unique opcodes. The big ones are
  vslh, vsubshs, vsrah, vspltish, vaddsws, update-form loads/stores (sthu, stfsu, lhzu, lfsu, lbzux...),
  bdzf, eqv, vpkswss128, vcfpuxws128, addc/addme/subfze.
- XenonAnalyse finds **0** jump tables. Its patterns are tuned for Sonic Unleashed and need extending for this compiler.
