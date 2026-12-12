# Playtest guide

Thanks for helping test the **Eat Lead PC port**. This page walks you through everything, step by step.
You don't need to know anything about GitHub or programming.

**It takes 15 minutes or so** (longer if your game file is on an older hard disk), most of it waiting while the game copies.

---

## 1. What you need

- **A Windows 10 or Windows 11 PC** (64-bit) with a reasonably modern graphics card. Most cards from the last eight years
  or so are fine.
- **About 7 GB of free space.**
- **A copy of your own Xbox 360 disc** of *Eat Lead: The Return of Matt Hazard* (USA/Europe version), saved as a single
  file ending in **.iso**. The next section explains this.

## 2. Get your game file

The port doesn't include the game. It uses the files from **your own disc**, so you need a copy of that disc on your PC
as an `.iso` file (called a *disc image*).

**Two important things first:**
- **A normal PC DVD drive can't read Xbox 360 games.** If you put the disc in your PC and copy it, you only get a small
  video that says "this disc must be played on Xbox 360". The setup will tell you if that's what you've got.
- **The PlayStation 3 version doesn't work.** It has to be the Xbox 360 disc.

**Ways people make a full copy of their own disc:**
- **An Xbox 360 that can copy discs to its hard drive.** Consoles running homebrew software can do this. You then move the
  file to your PC.
- **A PC DVD drive with special firmware.** Some older DVD drives can be set up to read Xbox 360 discs. Game preservation
  groups such as Redump document which drives work.

If you know someone who already does this, ask them to make the image from *your* disc.

**Please don't download the game from the internet.** Apart from the legal problem, downloaded copies are often altered,
and the setup will refuse them. We can't send you the game, and we won't link to it.

## 3. Download the installer

1. Go to the **[Releases page](https://github.com/HandsomeStrife/EatLeadRecomp/releases)**.
2. Find the newest release with **playtest** in its name, at the top of the page.
3. Under **Assets**, click **`EatLeadSetup.exe`** to download it.

You don't need a GitHub account to download.

## 4. Run the installer

Double-click `EatLeadSetup.exe` (it's usually in your **Downloads** folder).

**Windows may show a blue box saying "Windows protected your PC".** That's normal for small free projects that haven't paid
for a signing certificate.
1. Click **More info**.
2. Then click **Run anyway**.

![Illustration: click "More info", then "Run anyway"](docs/playtest/smartscreen.svg)

Then click **Next** until it finishes.
- It installs just for you, so it won't ask for an administrator password.
- It puts an **Eat Lead** shortcut on your desktop:

![Setup: the desktop shortcut](docs/playtest/setup-1-shortcut.png)

- Leave **"Start Eat Lead and set up the game"** ticked, and click **Finish**:

![Setup: finished](docs/playtest/setup-2-finish.png)

## 5. Set up the game

The first time the game starts, it asks for your game file. This setup opens in a normal window (not full screen), so you can
see File Explorer next to it. When you click **Play**, the game starts full screen as usual.

**If it finds your game by itself** (it looks in Downloads, Desktop and Documents), just click **Use this file**:

![The setup found the game file](docs/playtest/1-welcome-found.png)

**If it doesn't find it**, give it the file in one of these ways:
- Click **Find my game file...** and choose your `.iso`.
- Or open the folder with your `.iso` in File Explorer, **drag the `.iso` file onto the setup window** and let go.
- Or click **More options**, paste where the file is into the box, and click **Use**.

Next, it checks the file is the right game. Click **Install**:

![Ready to install](docs/playtest/2-ready.png)

Copying can take a while, especially from a hard disk. The page shows how much is done and roughly how long is left. You can **Cancel** and carry on another time; nothing is lost.

![Installing](docs/playtest/3-installing.png)

When it says **All set!**, click **Play**. If you want the disk space back, you can first tick **Delete my game file**: the
`.iso` goes to the Recycle Bin (you'll need it again only if you ever reinstall or repair the game):

![All set](docs/playtest/4-done.png)

From now on, just use the **Eat Lead** shortcut on your desktop.

**Settings:** **Options** (on the main menu or the pause menu) opens **PC Settings**, the one settings menu. The game's own
options are in it too: the four volumes on the **Audio** page, **Brightness** on **Display**, and **Invert vertical aim**
(controller and mouse together) and **Controller aim speed** on **Controls**. They are the same in every save slot. The
game's picture of the controller (its Controller Layout screen) isn't in PC Settings yet: a page of our own showing what
each button does comes in a later version. The first time you play this version, your sound, brightness, aim speed and invert are copied over from
your save, so nothing changes. If you would rather have the game's original Options screen back, it is a setting on the
**Game** page. If dark areas look too dark on your monitor, set **Display › Display type** to **PC monitor**, or raise
**Brightness**.

**The icon:** once the game has started, your shortcuts and the game window change to the icon on
your Eat Lead disc. The taskbar button follows from the next start, not straight away. To keep the
port's own icon, turn off **PC Settings › Display › Game icon from your disc**; the taskbar button
changes back at the next start there too.

### Skipping cutscenes

- In a cutscene, press **START**, then **Y** (on keyboard and mouse: **Esc**, then **Q**). The game's pause menu opens on
  START, and a small prompt under it says which button skips.
- **One skip covers the whole scene.** When several cutscenes play one after another, they are all skipped, up to the
  moment you can move again.
- Where the game doesn't open its pause menu on START, the prompt changes to **START  Skip cutscene**: press START again
  to skip.
- Fights with button prompts (the boss "press the button" sections) are part of the game: there is no skip prompt in them,
  and they can't be skipped.
- To skip every cutscene without pressing anything, turn on **PC Settings › Game › Skip cutscenes automatically**. The
  intro logos follow **Skip intro movies**, and story movies still skip with A or START.

If a cutscene can't be skipped, or the prompt shows up while you are playing, please report it (section 7) and say which
level you were in and what was happening.

## 6. If something goes wrong

The setup explains what's wrong in plain words. Here are the common ones:

| What it says | What to do |
|-|-|
| *This is the PlayStation 3 version of Eat Lead* | Only the Xbox 360 disc works. |
| *This copy only has the "play this disc on Xbox 360" message* | The disc was copied in a normal PC drive. See [section 2](#2-get-your-game-file). |
| *This is a different Xbox 360 game* | Choose the Eat Lead file. |
| *This is Eat Lead, but a different version of it* | Your copy is from another region or was changed. Please send us a report (below). |
| *This game file is incomplete* | The copy didn't finish. Copy the file again. |
| *There isn't enough free space* | Free up some space, or click **Change where it goes** and pick another drive. |
| *Some of the game files are damaged* | Make a new copy of the disc if you can. **Install anyway** may work. |
| *This is a compressed (zipped) file* | Right-click it, choose **Extract All**, then use the `.iso` that comes out. |

![Example: the PS3 version was chosen](docs/playtest/5-wrong-disc.png)

**Before it starts, the setup may also warn you about your PC:**
- **An old graphics driver:** it gives you a link to download a new one.
- **An old version of Windows.**

## 7. Report a problem

Whenever something goes wrong (a crash, a glitch, a confusing message), use **Report a problem**. In the game, open
**Options**, go to the **Updates** page and choose **Report a problem**. If the game won't start, the same button is at the
bottom of the setup window.

It saves a file called **`EatLead-problem-report-....zip`** on your **Desktop**. Send that zip, plus a sentence about what
happened, to the person who invited you to the playtest.

The report contains the game's logs, its settings and a description of your PC, such as the graphics card and Windows
version. It does **not** contain your name, your user name, the PC's name or any of your own files: those are removed
before it's saved.

## 8. Updates

When a new playtest build is out, the game notices in the background while you play. **The next time you start it**, it
shows what's new: click **Update**.

It downloads the new version and restarts by itself. Your saves, settings and game files are kept. If an update ever fails to
start properly, the game offers to go back to the previous version.

If you start the game from **Recomp Launcher**, the launcher keeps it up to date instead: the game doesn't offer its own
updates, and the **Updates** page says so.

If your PC loses power in the middle of an update and the game won't start at all afterwards, run `EatLeadSetup.exe`
again (download it from the Releases page if you need to). It repairs the program; your saves, settings and game files
stay as they are.

## 9. Save slots (more than one playthrough)

The original game keeps one save. On PC you can keep several, each one a separate playthrough with its own progress and
achievements. Your existing save is **Save 1**, and it stays exactly where it always was.

**To start a new game without losing your current one:**
1. In the game, open **Options** (it opens **PC Settings**), go to the **Game** page, choose **Switch save** and press **A**. It
   now says *Scheduled*.
2. Press **X** to restart now, or just play on: it happens the next time you start the game. In a level, restarting loses
   what you did since your last checkpoint, so the game asks first.
3. The game opens on **Choose a save**. Pick **+ New save slot**, press **A** to make it, then **A** again to play it. A new
   slot is empty, so the main menu says **New** instead of **Continue**.

**Once you have more than one slot**, *Choose a save* shows every time the game starts, with the one you played last already
selected: press **A** (or **Enter**, or click **Play**) to carry on. Each slot shows its chapter and when you last played it.

| | Controller | Keyboard | Mouse |
|-|-|-|-|
| Play the selected save | **A** | **Enter** | **Play**, or double-click |
| Rename it | **Y** | **F2** | **Rename** |
| Delete it | **X** | **Delete** | **Delete** |
| Quit | **BACK** | **Esc** | **Quit** |

- **Renaming with a controller:** up and down change a letter, left and right move along the name, **X** removes a letter,
  **A** saves it and **B** cancels. On a keyboard, just type.
- **Deleting always asks first, with No selected.** A deleted slot goes to the **Recycle Bin**, so you can still get it back.
  Deleting **Save 1** empties it instead: it stays in the list, ready for a new game.
- You can't switch slots while you're playing: switching always restarts the game. And if the game is somehow running
  twice, the second copy can't use the slot the first one is playing.
- If you play with **Resume where you left off** switched on, it continues the slot you picked.

**Backups.** Each time the game starts, it keeps a copy of that slot's save, if it changed since the last copy. It keeps the
last three, in the slot's `save-backups` folder (`1` is the newest): for Save 1 that is
`%APPDATA%\EatLeadRecomp\user\save-backups`, for the others `%APPDATA%\EatLeadRecomp\user-slots\<number>\save-backups`. To go
back to one, quit the game and copy the `B13EBABEBABEBABE` folder from inside a numbered backup over the one next to
`save-backups`. These copies only last three changes: once the game saves again, the next start copies that.

**If the save looks damaged** (the wrong size, or not laid out the way the game writes saves, as a crash while saving can
leave it), the game doesn't copy it, so it doesn't push out a good copy. If it has a good backup of that slot, it also
puts a copy of that last good save in `save-backups\before-damage\<date and time>`, where the three-copy rotation never reaches: the game never replaces or
removes it, even after you start over and save many times. Before the game starts, a message says so, with a button
that opens that folder. It shows until you press OK, also if you only have one slot, and comes back only if a different
save goes bad later. To go back to that copy, quit the game and copy everything in its folder into the slot's folder
(`user\` for Save 1), replacing the files there. Deleting a slot (or clearing Save 1) sends these copies to the Recycle
Bin with the rest of it.

**Going back to the previous version** (PC Settings, or when the game offers it after a bad update) plays the **first save slot**:
older versions don't have save slots. If you are on another slot, the game says so before going back. Your other slots are kept
and come back when you update again.

## 10. Uninstalling

Open **Settings → Apps → Installed apps**, find **Eat Lead PC port**, and choose **Uninstall**. It asks:
- whether to delete the installed game files (about 6 GB). Only the files the game installed are removed: anything else
  you keep in that folder stays. If some can't be deleted (another program is using them, say), it tells you which
  folder they are still in;
- whether to delete your saves (every save slot) and settings. The answer is **No** unless you say otherwise.

If you uninstall quietly (for example from a script, with `/SILENT` or `/VERYSILENT`), it can't ask, so it keeps the game
files (about 6 GB, normally in `%LOCALAPPDATA%\Programs\EatLeadRecomp\game`) and your saves and settings
(`%APPDATA%\EatLeadRecomp`). Delete those folders yourself if you don't want them.

---

*An unofficial fan project, not affiliated with or endorsed by Vicious Cycle, D3Publisher or Microsoft. Controls and the
list of what's improved are in the [README](README.md).*
