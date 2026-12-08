# Getting the game files from your disc

EatLeadRecomp needs the files from **your own** Xbox 360 disc of *Eat Lead: The Return of Matt
Hazard* (USA/Europe, title ID `445007EB`). The game's code and data are not included in the port,
and they can't be downloaded from this project.

The install wizard accepts either of these:
- a **disc image** (`.iso`) of the disc, or
- a **folder** with the disc's files extracted, the one that contains `default.xex`.

## Why a normal PC DVD drive isn't enough
An Xbox 360 game disc has two parts. A normal PC drive can only read the small video part, which
plays a "This disc must be played on Xbox 360" message. The game itself sits in a partition that
stock PC drives refuse to read. If you pick a copy made that way, the wizard tells you it only
contains the video partition.

## Ways to make a full copy
- **A PC DVD drive with dumping firmware.** Some older PC drives can be flashed with firmware that
  reads Xbox 360 game partitions (commonly called Kreon firmware). Preservation projects such as
  Redump document which drives work and how to make a verified image.
- **An Xbox 360 that can copy discs to its hard drive.** A console running a homebrew dashboard can
  copy the disc to its drive as a folder or an ISO. Transfer it to your PC over FTP or USB. A folder
  copy works as long as it contains `default.xex` and the other game folders.

Either way, keep the copy for yourself. Don't download disc images from the internet: besides the
legal problem, they're often modified, and the wizard will reject copies that don't match.

## If the wizard says your copy doesn't match
- **"A version this release doesn't support"**: the game executable differs from the one the port is
  built from. That happens with a different region or a modified copy. Run
  `eatlead-disc-tool hash-report <your.iso>` (or attach the wizard's report) to a GitHub issue. It
  lists file names, sizes and hashes only, never game data.
- **"Some files don't match"**: a few data files differ. A fresh dump usually fixes it. You can
  choose "Install anyway", but the game may misbehave where those files are used.
- **"The disc image is incomplete"**: the copy stopped early. Copy or download it again from your
  own source.
- **"PlayStation 3 version"**: the PS3 release can't be used. This port needs the Xbox 360 disc.
