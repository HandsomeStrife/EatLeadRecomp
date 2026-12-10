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

Whenever something goes wrong (a crash, a glitch, a confusing message), click **Report a problem** at the bottom of the
setup window. The in-game menu will get the same button later.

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

If your PC loses power in the middle of an update and the game won't start at all afterwards, run `EatLeadSetup.exe`
again (download it from the Releases page if you need to). It repairs the program; your saves, settings and game files
stay as they are.

## 9. Uninstalling

Open **Settings → Apps → Installed apps**, find **Eat Lead PC port**, and choose **Uninstall**. It asks:
- whether to delete the installed game files (about 6 GB). Only the files the game installed are removed: anything else
  you keep in that folder stays. If some can't be deleted (another program is using them, say), it tells you which
  folder they are still in;
- whether to delete your saves and settings. The answer is **No** unless you say otherwise.

If you uninstall quietly (for example from a script, with `/SILENT` or `/VERYSILENT`), it can't ask, so it keeps the game
files (about 6 GB, normally in `%LOCALAPPDATA%\Programs\EatLeadRecomp\game`) and your saves and settings
(`%APPDATA%\EatLeadRecomp`). Delete those folders yourself if you don't want them.

---

*An unofficial fan project, not affiliated with or endorsed by Vicious Cycle, D3Publisher or Microsoft. Controls and the
list of what's improved are in the [README](README.md).*
