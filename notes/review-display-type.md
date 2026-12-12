# Review: PR #47 Display type (port feat/display-type 4451b66, SDK eatlead/display-gamma-type 3f78115)

## Verdict
- **Port PR #47: merge.** Merging before the SDK pin moves is harmless, because the row stays hidden until then. One small edge case is worth a one-line fix but doesn't block (finding 1).
- **SDK branch: fit to merge into eatlead/main.** It merges cleanly onto 306e250. I built and tested that merge locally (v0.13.1-14-gdb40be77) and didn't push it. Optionally, add one test line for the power's lower limit (finding 2).

## How it was tested
- **Build:** the port at 4451b66, with the SDK at a local merge of 3f78115 onto eatlead/main. The game's SDK version check passes (0.13.1.14).
  - Whoever moves the pin should know that `build-sdk.ps1` (and so `build-main.ps1`) runs `git submodule update` first. That quietly resets the SDK to the old pinned commit. My first build used the old SDK and hid the row, so I rebuilt the SDK by hand.
- **Unit tests:** the port's settings menu test passed, and the SDK video tests passed (41 checks).
- **Game runs:** D3D12 on this PC, driven only by the game's own autoplay scripts, so no keys or clicks went to the desktop. I used my own user, cache, log and config folders.
  - Dan was using the desktop, so the game window was never in front. I copied just the game window with `PrintWindow`, which needs no focus. That copy is taken after the display gamma step, and it reproduces the author's numbers: TV about 50, PC about 62 (average brightness on a 0–255 scale).

## Review points
- **SDK default:**
  - Unset means the same type (2) and power (2.22222233) as before, and the unit test pins both.
  - In a config file, `display_gamma_type = 7` and `display_gamma_power = 0.0` are ignored with a warning. The output is then the TV default (title brightness 51.4).
  - Types 0 and 3 pass the SDK's range check, but they can't break anything. In the game's own code, any type other than 1 or 3 is treated as HDTV, so unknown values give the harmless answer.
- **Power:**
  - "PC monitor" is type 1 (sRGB), and the game's type-1 path never reads the power. Only type 3 uses it, and the menu never offers type 3.
  - The game clamps every ramp entry to 0..1023, so no power in the allowed 1–3 range can break the ramp. The lower limit is what blocks a power of 0, which would make the game divide by zero and turn the ramp black.
- **Dirty flag:**
  - The game rebuilds its ramp from inside Present, on the game's main thread, after testing and clearing the flag. The port sets the flag from the world tick on that same thread, exactly as PR #43's Brightness does.
  - Each rebuild re-reads both the current gamma and the current display type, so Display type and Brightness combine rather than fight. I didn't run the two together, because there's no merged build.
  - Each change applied within one frame (the rebuild was logged within about 15 ms) in every situation I tried:
    - the title screen before any profile exists (where the game is paused);
    - with PC Settings open;
    - during the new-game load and Intro movie;
    - with the game's pause menu open over a cutscene;
    - during level 1's opening cutscene, unpaused;
    - at the start of gameplay.
  - No crashes or script failures. Grabs taken a second or more apart can't show flicker, but none showed a black or half-applied frame.
- **Persistence:** PC monitor is saved to the config. After a restart the first frame already has PC brightness (63.3), and the row reads "• PC monitor".
- **Translations and help text:** the row label, help text and both values are there in all five languages.
- **Overlay colours:** with PC Settings open, the panel measures the same for TV and PC monitor (row 44.8 vs 44.8, tab 188.18 vs 188.18). Only the game picture behind the panel gets brighter. The game's own pause menu does brighten, which is expected, because the game draws it before the gamma step.
- **FSR/CAS:** no brightness change. TV goes 51.4 → 51.2 with FSR, and PC goes 62.8 → 63.0 with FSR and 63.0 with CAS. I didn't judge sharpness.
- **TV unchanged:** it uses the same constants as before, so the game builds the same table. The title measured 51.4, against 50.1 and 50.3 in the author's Linux runs.

## Findings
1. **Minor (port): a change made very early can be missed.** The port doesn't ask for a rebuild the first time it sees the setting. A change made after the game's first ramp build but before the first world tick is therefore never applied.
   - I reproduced it with the intro movies turned on, changing the type during a logo movie. The title stayed at TV brightness (51.3) while the setting said PC monitor.
   - With the intro skipped (the default), a change at launch works (63.3).
   - Users can't open PC Settings that early; they could only hit this through the F4 engine settings list. It corrects itself on the next change or restart.
   - The fix is one line: record the setting's starting state in `Install()`, or ask for a rebuild the first time. The matching check in the unit test would need updating.
2. **Test gap (SDK):** widening the power's range to 0–3 leaves the SDK tests green. I suggest adding `CHECK_FALSE(settings.display_gamma_power.Set(0.0));`.
3. **Nit (port):** `OnFrame` looks the setting up by name on every world tick. It's cheap, but it could be looked up once.
4. **Process hazard:** the Roaming AppData config write described at the top.

## Mutations I ran (all restored; `git status` clean)

| Mutation | Result |
|-|-|
| Port: keeps the old state when the setting disappears | caught |
| Port: German "PC monitor" text blanked | caught |
| Port: change detected only on bigger jumps | caught |
| SDK: type range removed | caught |
| SDK: type range widened to 0–4 | caught |
| SDK: power range widened to 0–3 | **not caught** (finding 2) |

I didn't run the Linux headless suite; that's the manager's.
