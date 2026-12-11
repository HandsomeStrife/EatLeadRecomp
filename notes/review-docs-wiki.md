# Review: PR #38 (README keys/report/wiki) and the wiki drafts

Reviewed against the released tag **v0.1.0-playtest.2** (port source, plus the SDK at its pinned commit f0c1a4a),
with save slots checked against main (d5810ca, PR #37). I did not edit anything and did not use the Windows PC.

**Verdict: not yet.** Most of it is accurate and well written. But four things must be fixed first:

- The console instructions are wrong, and they also show up garbled on the page.
- Two numbered steps in Installing show up glued to picture captions.
- The report's privacy promise says more than the code does.
- The README links to wiki pages that don't exist yet.

The rest are small corrections.

No private details found: I searched for 192.168, dan@, cluemail, Users\dan, /home/dan and cerberus in all 12 drafts and
the PR's README, and found none.

---

## Must fix

### 1. Keys-and-tools: the console's Esc key closes the console
Code: `sdk/src/ui/overlay/console/view.cpp:54-61`. When you press Esc while typing in the console box, it calls
`host_.Hide()`, which closes the console. Esc doesn't just leave the box.

- **Keys-and-tools.md line 19-20.** This is wrong. It also shows up garbled: the two lone backticks on those lines pair up,
  so everything between them shows as code (checked with pandoc, GitHub-style Markdown). Replace both lines with:
  "To close the console, press **Esc**. (While you are typing in it, the key under Esc types a character instead.)"
- **Keys-and-tools.md line 57.** "Press **Esc**, then **`**, to close the console" closes the console and then opens it
  again. It should say: "3. Press **Esc** to close the console."
- Wherever the backtick key appears in a paragraph that has another backtick, write it as ``` `` ` `` ```, or just
  call it "the key under Esc". Then it can't pair up with another backtick.

### 2. Installing.md lines 31 and 38: steps 3 and 4 run into the captions
A caption line with no blank line after it pulls the next numbered step into its paragraph. You get
"*Windows SmartScreen: click More info, then Run anyway.* 3. Click Next..." as one line, and the "3." and "4." steps
aren't numbered (checked with pandoc). Put a blank line after each caption. Better still, indent the screenshot and
caption by 3 spaces so they sit inside step 2 or 3 and the list stays one list.

### 3. The privacy promise in the report (README in the PR, Reporting-a-problem.md line 45-46)
Code: `port/launcher/core/report.cpp`. It removes these and nothing else: the Windows user name (USERNAME), the PC name
(COMPUTERNAME, USERDOMAIN), the profile folder path, and any name after `Users\`. It never looks up the person's real
name. The zip also holds `install.toml`, which has the full path of the game file and folder, and the logs, which have
paths. So a folder called `D:\Jane Smith\Games\eat lead.iso` would stay in.

- **README (PR), "Report a problem", 3rd bullet.** "Your name, user name and PC name are removed." It should say: "Your
  Windows user name and your PC's name are removed. Other folder names, like where your game file is, are left in."
- **Reporting-a-problem.md line 45-46.** "It does **not** hold your name, your Windows user name, your PC's name..." It
  should say: "Your Windows user name and your PC's name are taken out of every file before the zip is saved. It does
  not include your saves. Folder names are left in, such as where your game file is. You can open the zip and read
  every file to check."
- **Reporting-a-problem.md line 38-43.** Also list "where your game files are" (install.toml), so the list matches what
  is actually in the zip.

### 4. README links to the wiki, but the wiki is empty
`https://github.com/HandsomeStrife/EatLeadRecomp/wiki/Keys-and-tools` currently redirects to the empty `/wiki/`.
Publish the wiki pages **before** merging PR #38. Otherwise the three new README links (wiki, Reporting-a-problem,
Keys-and-tools) are dead.

---

## Should fix (wrong or misleading facts)

### PC-Settings.md
- **Line 34-35, restart line "at the top".** The "Changes that apply after a restart: n" line, with **Restart now**, is
  at the **bottom**: it's in the footer, under the help text and above the button prompts
  (`eatlead_settings_menu.cpp` DrawFooter). It should say: "A line at the bottom counts these changes."
- **Line 34-35, the X / F key.** On the **Key bindings** page, X (F) removes a key instead of restarting. Add: "(On the
  Key bindings page, click **Restart now** instead.)"
- **The Restart tag is missing on several rows.** These rows show a **Restart** tag in the game, because their settings
  are marked "requires restart" or "locked in game":
  - Frame rate
  - Resolution scale
  - Anti-aliasing (FXAA)
  - Language
  - Skip intro movies
  - Faster level loads
  - Render path and Decal flicker fix (both Advanced)

  The page only says this for **Allow tearing**. Add "Needs a restart." to each of these rows, the same way the
  tearing row does it.
- **Lines 121-126, "Sensible settings".** All three suggestions (Resolution scale, Upscaling, Frame rate) need a restart
  to show, except Upscaling. Add a step: "Then choose **Restart now** at the bottom of the menu."
  Troubleshooting.md lines 104-107 need the same step.
- **Line 113, Time between checks.** "from 1 to 168" sounds like any number. The choices are 1, 3, 6, 12, 24, 72 or 168
  hours (`eatlead_settings_menu_rows.cpp`). Say that. Updating.md line 33 needs the same change.
- **Line 17-24, the "Keyboard" column.** Q (default), Shift/R (pages) and F (restart) only work while **Keyboard and
  mouse** is Auto or Always. With it **Off**, the keys are: arrows, Enter/Space, Esc, **Delete** for default, and
  **Page Up / Page Down** for pages (`KeyboardNav`). Add one line under the table about this.
- **Line 23, mouse.** "Right-click the row" only works on the row that's already highlighted. It should say: "Click the
  row, then right-click it."
- **Line 37, Locked.** "set on the command line" is jargon. It should say: "**Locked**: this was set when the game was
  started (for example by a shortcut), so it can't be changed here."
- **Line 82, Alt key.** The menu shows the value as **Walk (hold)** (`action.walk`), not "Walk".
- **Line 65, Render path.** Also has an **Auto** choice. Optional: "RTV (the default), Auto or ROV."

### Controls.md
- **Lines 67-70, "Changing keys".** There is no "Add key" item to choose, and "Remove key" isn't a menu item either.
  They are the button prompts at the bottom. Selecting the row starts listening for a key straight away, and X / F
  removes the **last** key on that row (`Handle`, kAccept / kAlt). It should say:
  1. In the game, open **Options**, then **PC Settings**.
  2. Go to the **Key bindings** page.
  3. Move to an action, such as **Reload**.
  4. Press **Enter** (or **A** on a controller). Then press the key or mouse button you want to add.
     To cancel, hold **Esc** (on a controller, hold **LT** and **RT**).
  5. To take off the last key you added, press **F** (or **X** on a controller).

  The footer shows "Add key" and "Remove key" next to these buttons.
- **Line 3-4.** "the game follows whichever you used last" is only true with **Keyboard and mouse** set to **Auto**, the
  default. Add "(with the default setting, **Auto**)".

### Updating.md
- **Lines 54-61.** An interrupted update is undone automatically at the next start. The game then says **The update to
  ... was interrupted** and "It was undone, so you're still on ..." (`update_flow.cpp:151`). Say that first. Then keep
  "download EatLeadSetup.exe again" as the fallback.
- **Line 33.** Same as PC-Settings line 113 above.

### Installing.md
- **Line 11.** "Find the newest release with **playtest** in its name." The Releases page also has a pre-release
  called **Playtest update feed** (tag beta-channel), which has no EatLeadSetup.exe. It should say: "Find the newest
  release called **Eat Lead PC port ... (playtest)**." Alternatively, link straight to the current release, as the
  README does.
- **Line 58.** "For the last two" is unclear, because the second bullet holds two problems. It should say: "For any of
  these except the old driver, the game probably won't start until they are fixed."

### Saves.md
- **Line 68.** "You will pick a slot from a **Choose a save** screen when the game starts." On main, the picker only
  shows when you have more than one save, or when you ask for it with **Switch save** in PC Settings (notes/save-slots.md
  line 151). It should say: "When you have more than one save, a **Choose a save** screen opens when the game starts."
- **Line 60, and Uninstalling.md line 18.** "The answer is **No** unless you choose otherwise / you choose **Yes**"
  reads oddly. It should say: "**No** is already selected. Click **Yes** only if you want them deleted."
- **Lines 21-24 (Select Map overwrite warning, chapter name "Hide and Sake").** I can't check these from the code: they
  are game text. Check them against the screenshot when it's taken.

### Reporting-a-problem.md
- **Line 68.** Add for the portable copy: "If you use the portable `.zip` copy, the logs are in the **logs** folder
  inside the game's folder."

### README (PR #38)
- **"Report a problem", 2nd bullet.** "choose **Open the install wizard**. Start the game again". Add "Quit the game,
  then start it again", as the wiki does.
- **Outside this PR's diff, but on the same branch:** the progress table row **Save slots** says "see PLAYTEST.md" and
  mentions **Switch save**. A playtest.2 tester won't find either one. Add "(next playtest)" to that row.

---

## Plain English (smaller)

- **Home.md line 9.** "It is not an emulator." That's jargon without an explanation. Drop it, or say "It runs the game
  directly, without pretending to be an Xbox."
- **Installing.md line 118, and Troubleshooting line 60.** "shaders" is used without explaining it. Add once: "shaders
  (the small programs that draw the graphics)".
- **PC-Settings.md.** These terms appear with no explanation: VRR, G-Sync/FreeSync, FSR, CAS, FXAA, dead zone. One short
  phrase each would help, for example "FSR and CAS: ways to sharpen the picture". The Advanced rows are fine, because
  the page says to leave them alone.
- **Uninstalling.md lines 23-30, "Quiet uninstall".** This is for script users. Move it to the end, under a heading
  "(advanced)", like Keys-and-tools does.
- **Getting-your-game-file.md line 45.** "the setup refuses copies that don't match the original disc". Damaged copies
  can still be installed with **Install anyway**, so it should say "may refuse".

---

## Checked and correct

- **Keys:** F3, F4, F7 and the console key match the SDK (`ui_system.cpp:36-41`).
  - The console key is a scancode under SDL3, which is the default driver, so "the key under Esc" is right on French and
    German keyboards too.
  - F10 / F8 / F9 and their settings (`eatlead_kbm.cpp:397-405`) match.
  - The console's `help` and `clear`, `name` and `name value` match.
  - The Optimising shaders skip keys (Enter, Esc, A) match.
- **Defaults:** every "Starts as" value matches the tag. That includes the port's own choices: 2x, 16x, RTV, the decal
  fix on, and mute in the background on (`eatlead_focus`).
- **PC Settings:** all row names and choices match `eatlead_strings.cpp` / `eatlead_settings_menu_rows.cpp`. Next start is
  correctly shown on the five Updates rows and on Resume on launch.
- **Setup screens:** every quoted message matches `wizard_dialog.cpp` / `probe.cpp` / `preflight.cpp`, including the
  Troubleshooting table.
  - **Report a problem** is on every setup screen.
  - **Quit** is next to it on the first screen, which is the screen you get when you reopen the setup from PC Settings.
- **Updates:** the Update / Later / Skip this version buttons and their texts match. So do "always offered the next
  playtest" (a prerelease build follows the beta feed, `update_flow.cpp:47`) and the rollback offer and its texts.
- **Report:** the file name, the Desktop location, the three newest logs, and that it doesn't send anything all match.
- **Paths:** `%APPDATA%\EatLeadRecomp` (eatlead.toml, user\) and `%LOCALAPPDATA%\EatLeadRecomp\logs` match.
  `...\Programs\EatLeadRecomp\game` is right for the default install.
- **Uninstall:** both questions, No as the default, the cache always removed, and a quiet uninstall keeping everything
  all match `setup.iss`.
- **Save slots and backups:** marked "Not in the current playtest yet" on Saves and Keys-and-tools. The keys (Enter, F2,
  Delete, Esc), the 3 backups, and "Save 1 stays where it is" match main.
- **Links:** every link between pages and every #anchor resolves. All 11 pages are in the sidebar.

---

# Re-review (PR #38 at 3ecc08e, and the wiki drafts as of 11:45)

**Verdict: not yet, but only one sentence is holding it up.** Change the line about the in-game report button
(below). Then the wiki can be published. Merge PR #38 after the wiki pages are live.

## My items: all applied, none declined

**Must fix: all 4 done.**
1. **Console instructions.**
   - Keys-and-tools line 19 now says "press **Esc**", and step 3 at line 56 says the same.
   - I checked the new sentence, "the key under Esc types a character while you're typing", and it's true. The overlay
     sees each key press first. While the console box is active it keeps the key, so the console-key shortcut never
     fires (`sdk ui_event.cpp:113-117`, `imgui_host.cpp:580`).
   - The backtick no longer pairs up with anything, in the wiki or the README (checked with pandoc).
2. **Installing steps.** The captions are now indented inside their steps. Steps 1-4 show up as one numbered list, and
   no caption runs into a step anywhere.
3. **Privacy wording.** README and Reporting-a-problem lines 42 and 46-48 now match `report.cpp`: user name and PC name
   are removed, folder names stay in, and the install record is listed.
4. **Wiki before README.** The PR body says to publish the wiki first. The wiki is still empty
   (`/wiki/Reporting-a-problem` redirects to `/wiki/`), so the PR stays unmerged until the pages are pushed.

**Should fix: all done, and each one checked against the tag.**
- **PC Settings:**
  - The restart line is now at the bottom, and the Key bindings exception is there.
  - "Needs a restart" is on exactly the right rows: Frame rate, Allow tearing, Resolution scale, FXAA, Render path,
    Decal fix, Language, Skip intro and Faster loads. Each of these is either a requires-restart or a frozen setting.
  - The Time between checks list matches the rows file.
  - The note about keys when Keyboard and mouse is Off matches `KeyboardNav`.
  - The right-click wording, Locked, Walk (hold) and Render path Auto are all correct.
- **Sensible settings and Troubleshooting:** the restart step is there. They correctly leave out Upscaling, which
  changes straight away.
- **Controls:** the new key-changing steps match the menu code: Enter/A starts listening, hold Esc (or LT+RT) cancels,
  and F/X removes the last key. The Auto wording is in.
- **Updating:** the interrupted-update section matches `update_flow.cpp:151-152`. The time-between-checks list is fixed.
- **Installing:** the release name now names the release properly and tells people to ignore "Playtest update feed".
  The before-we-start wording is clearer.
- **Saves:** the Choose a save screen now says it opens "when you have more than one save" (main, notes/save-slots.md).
  The uninstall default wording is fixed, here and in Uninstalling.
- **Reporting:** the portable logs folder is added. It's right: logs go in the game's own folder.
- **README:** "Quit the game" is added, and the save slots row now says "next playtest".
- **Plain English:** "emulator" is replaced, shaders are explained once on each page that uses the word, FSR/CAS, VRR and
  dead zone are explained, Quiet uninstall has moved to the end as "(advanced)", and "may refuse" is in.

## New problems the fixes introduced

1. **"An in-game report button is coming in the next playtest" isn't backed by any code yet.** It's in the README
   ("Report a problem", 1st bullet) and Reporting-a-problem.md line 11.
   - The `feat/report-in-game` branch has no commits beyond main.
   - Its worktree has uncommitted changes only.
   - There is no PR, and nothing on main.

   Save slots are different: they really are merged and waiting. Promising a feature that hasn't been reviewed is the
   kind of claim this review exists to stop. **Change both to:** "There isn't one inside the game yet. We're working on
   it." Then update both when the feature is merged.
2. Small: the PC Settings restart key (line 39), and Controls step 5 (remove a key), only work while Keyboard and mouse
   is Auto or Always. With it Off, F does nothing. You would need **Restart now** with the mouse, or a controller.
   Optional: add "(with Keyboard and mouse Off, use a controller or the mouse)". It doesn't block publishing.
3. Small: the PR #38 body says "The status table is unchanged". The save slots row in that table has now changed.
   Update the PR description.

## Checks run again
- No more backtick pairing on any page.
- No caption runs into a step.
- Every link between pages and every #anchor resolves (pandoc ids).
- No private details (192.168, dan@, cluemail, Users\dan, /home/dan, cerberus) in the 12 drafts or the PR README.
