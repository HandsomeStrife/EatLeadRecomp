# Third-party code and assets

What the port's own sources use that someone else wrote, and under which licence. The ReXGlue SDK
(`third_party/rexglue-sdk`) lists its own dependencies.

## Code

| What | Used by | Licence | Notes |
|-|-|-|-|
| stb_truetype (Sean Barrett), as `imstb_truetype.h` in the SDK's Dear ImGui | `port/src/eatlead_glyph_sheet.cpp`: rasterises the key labels on the keyboard and mouse prompt sheet | MIT or public domain (Unlicense), the user's choice | Compiled from the SDK's copy into a private (static) instance; no copy in this repo. |
| Dear ImGui (Omar Cornut), through the SDK | `port/src/eatlead_glyphs.cpp`: the keyboard and mouse panel on the Controller Layout screen | MIT | Part of the SDK. |
| AMD FidelityFX CAS (2020) and FSR 1 (2021), through the SDK | the SDK's presenter effects, `gpu.xenos.present_effect=cas` or `fsr` | MIT | Compiled shader bytecode in the SDK (`guest_output_ffx_*`); no copy in this repo. Licence texts in `THIRD_PARTY_NOTICES.txt`. |

## Art and fonts

- **Button prompt glyphs (keycaps, mice, arrows):** original, drawn by the port's own code at run time
  (`eatlead_glyph_sheet.cpp`). No icon pack or glyph image is used or shipped.
- **App icon (`release/icon`):** original, made for this project (a crosshair around the letters
  EL, drawn from rectangles and circles). Not taken or traced from the game, its logo or its box art.
- **Fonts:** none shipped. The key labels use a bold system font found on the player's machine at
  run time (Windows: Segoe UI Bold, Arial Bold, Tahoma Bold or Verdana Bold; Linux: DejaVu Sans
  Bold), or the file named by `eatlead_kbm.prompt_font`. Without one, a 5x7 pixel font of our own
  (`eatlead_glyph_sheet.cpp`) is used.
- **Game art:** the game's own button sheet is read from guest memory at run time to keep the pad
  glyphs that have no key bound. Nothing from the game is stored or shipped.
