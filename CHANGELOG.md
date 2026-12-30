# Changes

What is new in each version. The text of a release on GitHub is made from the
list here (`scripts/release-notes.sh`), so a version without one cannot be
released.

## PKP1.5

### What's New

**New mods to try, a shader pack about a quarter of the size, and less work for the graphics chip.** Do
you want the game just as it came? Turn on Vanilla Mode.

- **Smaller Shader Pack:** About a quarter of the size, with every shader still in it. A full pack went
  from 4.15 GB to 0.97 GB. New packs are made small, and the desktop app makes an older one small the
  next time you copy to your Switch. That takes minutes, not hours.
- **Lighter Shaders Does More:** Four more of the game's shaders have a lighter copy, for lighting and the
  final picture. At one spot outdoors, our Switch V2 needed 34.5 ms of graphics time per frame with the
  setting on, and 41.8 ms with it off (1280x720, Shadows Off, CPU 1224 MHz, GPU 768 MHz). It is on for new
  players. If you already play, it stays the way you had it. To add the new shaders to your pack, select
  **See Every Step → Shader Pack → Build Again**, then **Copy and Install**.
- **Vanilla Mode:** Play Pokopia as it came, with no mods, no cheats, and none of our tabs or buttons in
  the game. Turn it on in **Extras** in the PKP2NX app, or in the desktop app under **Settings → Open
  Setup**. Graphics settings and frame generation stay in the apps.
- **Shader Packs on Your Android Phone (Beta):** The new PKP2NX phone app builds the shader pack from your
  own dump, so your computer does not have to run for hours. It cannot go online and never asks for console
  keys. You still need a computer once, for the game's title. [How it works](docs/phone-app.md).
- **Events Through 2027:** Five more events from the game's own calendar are in the **Time** tab. The
  Hide-and-Sneak Contest on January 17 and Swirlix's Sweet Heart Swap on January 31 come first. The second
  name is ours, not the game's.

### New Mods to Try

All of these are off. In the game, open **Settings → Testing**, turn on **Testing Features**, then turn on
the ones you want. They need game version 3.0.0 and are off in Link Play. [All the details](docs/settings.md).

**Building**

- **Building Camera:** The camera moves up and back while you hold a block or furniture.
- **Free Building:** A building needs no materials and only one helper. Kits that ask for a
  certain helper keep all of theirs.
- **Undo Last Block:** Takes back the last block you placed or broke, up to ten in a row.
- **Look-At Info:** Shows the name of the block, furniture, or resident you look at.

**Getting Around**

- **Auto-Run:** Press the left stick in to keep going forward.
- **Minimap:** Shows the town map while you walk outdoors.
- **Resident Finder:** Open a resident's Pokedex entry, and the pause menu's map shows where it is.
- **Pokedex Teleport:** Press Minus on a Pokedex entry to stand beside that resident.
- **Go Home When Stuck:** Hold L + R + ZL + ZR for 3 seconds.

**Keeping Track** (each with its own tab in the game's Settings after a restart)

- **Daily Checklist:** Today's challenges, the shop's Today Only goods, your stamp card, and more.
- **Achievements:** 20 goals and your play time. Goals wait while a cheat is on.
- **What's Missing:** The items, habitats, dishes, and Pokedex entries your save still lacks, by name.
- **Item Finder:** Pick an item to see which boxes in this town hold it.
- **Legendary Tracker:** Tells you whether a legendary can appear on your next Dream Island trip. This one
  is a row in the Testing tab.

**Storage**

- **Cheaters Chest:** The shop sells an extra Storage Box for 500 Life Coins. It holds the same items in
  every town.
- **Bigger Portal Pod:** 140 slots in place of 80. Turn it off, and items on the extra pages wait in your save.
- **Bigger Stacks:** One slot holds up to 255 of an item. Before Link Play, or before you play this save
  without PKP2NX, turn it off and check that no stack is above 99. The game itself cuts larger ones.

**Pictures and Colors**

- **Free Photo Camera:** Press L + R in photo mode to move the camera anywhere in the town.
- **Hide Screen Info:** Hold the left stick in for a second to clear the screen for a picture.
- **Camera Distance:** Keeps the outdoor camera up to twice as far away.
- **Color Presets:** Vivid, Warm, Cool, or Black and White.
- **Colorblind Assist:** Moves colors apart that look alike to you.

**Fun**

- **Play as a Resident:** You look like the resident nearest to you. Nothing about it is saved.
- **Resident Battle:** The two residents nearest to you have a friendly match.
- **Your Own Music:** Plays your own WAV files in place of a town's music. Put them in
  `/switch/pkp2nx/games/pokopia/music/` on the SD card.

**Cheats**

- **Free Crafting:** Crafting needs no materials.
- **Gathering Boost:** Breaking and picking natural things gives 2, 3, or 5 times as much.
- **Longer Food Power-Ups:** A move powered up by a meal lasts 2, 3, or 5 times as long.

### Fixed

- **Updating the Windows App:** It could stop with "the app did not close" although the app had closed, or
  stop halfway when a virus scanner held a file. Both are fixed for updates from this version on.
- **USB Copies on Windows:** When the Switch takes nothing for 15 seconds, the app now asks you to look at
  the console's USB app. Before, the bar stood still for a minute and a half.
- **NUP Files on Windows:** If a file's path is too long for Windows, the app says so and tells you what to do.
- **Copying With Game Version 2.0.1a:** A new shader pack could stop the copy.
- **Extra Memory on 8 GB Consoles:** It now stops just before the graphics driver's limit of 4 GB.
- **Your Island Server:** The app now accepts an address with capital letters or spaces.
- **Connection Page:** It now shows when the connection to your Switch is lost.

### Known Issues

- **Smaller Shader Pack:** Your Switch can keep the large pack until your next update, also after a
  copy from the computer. The game plays the same with either pack. As long as
  **PKP2NX Rescue** can bring back a version from before PKP1.5, that version needs it.
- **New Mods:** They are new, so back up your save first. Please tell us what does not work.
- **Game Version 3.0.1:** Not supported yet. Stay on 3.0.0 for now.

### How to Update

Back up your save first: in the PKP2NX app, go to **Saves → Back Up Now**.

1. On your Switch, open the PKP2NX app and go to **App Settings → Updates**.
2. If updates are off, select **Turn Updates On / Off** first. Then select **Check for Update**.
3. On the computer, open the desktop app and accept its update. **On Windows with PKP1.4.3 or older,**
   download the new desktop app below and extract it to a new folder instead.

**If the update stops on Windows:** PKP1.4.4 still has the old updater. If it says "the app did not
close", select **Update Now** again. If that does not help, close the app, download this version, and
extract it over the app's folder. Your settings and shaders stay. If you use a portable copy and its `bin` folder has no `portable.txt` any more, first move `data` and `portable.txt` there from
`.pkp2nx-previous/bin`.

For PKP1.4.1 or older, or game version 2.0.1a, follow the steps for
[PKP1.4.2](../../releases/tag/vPKP1.4.2) first. You do not need a new shader pack.

You must own the game and supply your own dump. No game data is included.

## PKP1.4.4

**Bug fixes for both apps, and sorry for all the updates.** This is the fifth version in a few days, and
part of that is our fault: we missed bugs such as the Windows update button. Thank you for your
patience and your bug reports. The desktop app can now update itself on Windows, USB copies on
Windows are more reliable, and your Switch can make its own frame generation files.

You must own the game and supply your own dump. No game data is included.

### How to Update

Back up your save first: in the PKP2NX app, go to **Saves → Back Up Now**.

1. On your Switch, open the PKP2NX app and go to **App Settings → Updates**.
2. If updates are off, select **Turn Updates On / Off** first. Then select **Check for Update**.
3. **On Linux:** Open the desktop app and accept its update.
   **On Windows and Mac:** Download the new desktop app below. On Windows, extract it to a new folder.
   The Windows app you have now can't update itself. This one can, from the next version on.

For PKP1.4.1 or older, or game version 2.0.1a, follow the steps for
[PKP1.4.2](../../releases/tag/vPKP1.4.2) first. This version does not need a new shader pack.

### What's New

- **Frame Generation Files on Your Switch:** Copy the Lossless.dll from your own copy of Lossless
  Scaling to the SD card, then select **Extras → Experimental → Make the Files**. Tested on our
  Switch V1 and V2; on the V2 it took about 25 seconds.
  [Steps](docs/settings.md#experimental-frame-generation-lsfg).

### Fixed in the Desktop App

- **Update Now on Windows:** The button now installs the update and shows its progress.
- **USB Copies on Windows:** After you stop a copy, the next one now usually works without reopening
  the USB app on your Switch. It can take about 30 seconds to start. If it gets stuck, the app tells
  you what to do. You also see progress inside large files.
- **Updated Shader Packs:** A remade pack of the same size was skipped when you copied it to your
  Switch.
- **A Different SD Card:** The app now says when a card has nothing on it yet, and it remembers the
  SD card folder you chose.
- **Saves:** Backups show as soon as the app is open.
- **Mods and Cheats Tabs:** Hiding or showing them from the desktop app always failed. It works now.
- **Clearer Messages:** For a wrong IP address or port, a write-protected SD card, a wrong
  Lossless.dll, or an older pack.

### Fixed in the Switch App and the Game

- **The Game's Own Graphics Settings Are Back:** On game version 3.0.0, the game's **Settings** has its
  **Screen** tab again, with Graphics Quality and Lighting Range. Our tabs were hiding it.
- **Rare Crash While Loading:** Your Switch could take back memory that the game was just reading a file
  into, and the game closed.
- **Error When Closing the App:** If you opened the app from its own icon on the HOME Menu, closing it
  with **+** sometimes showed an error.
- **App Settings Open Faster:** With an update waiting for **Keep This Update**, the page took up to 16
  seconds on our Switch V1. It now takes about 2.
- **USB Mouse Aiming:** The marked block was away from the cursor. It should now be under it. We tried
  a Razer Naga Trinity before this fix. Other mice are not tested.
- **Frame Generation Status:** After a short game, the app showed far too few generated frames.
- **Missing Upscaling Choices:** If **SGSR 1** and **Catmull-Rom** are missing, the app now tells you
  how to get them: copy the game from your computer once more.
- **Island Server Search:** Pressing a button during the search could leave a window that never closed.
- **Link Play Support:** The page now also notices when ldn_mitm is on the SD card but does not start.
- **Rescue App:** It is now updated together with the PKP2NX app.

## PKP1.4.3

**Link Play and Cloud Islands are now easy to set up, right on your Switch.** The save editor also
scrolls correctly, and new players start with every mod off.

You must own the game and supply your own dump. No game data is included.

### How to Update

Back up your save first: in the PKP2NX app, go to **Saves → Back Up Now**.

1. On your Switch, open the PKP2NX app and go to **App Settings → Updates**.
2. If updates are off, select **Turn Updates On / Off** first. Then select **Check for Update**.
3. **On Linux:** Open the desktop app and accept its update.
   **On a Mac:** This version has no Mac app. A fix is planned for PKP1.4.4.
   **On Windows:** Download the new desktop app below and extract it to a new folder. The app's
   **Update Now** button does not work on Windows yet. A fix is planned for PKP1.4.4.

For PKP1.4.1 or older, or game version 2.0.1a, follow the steps for
[PKP1.4.2](../../releases/tag/vPKP1.4.2) first. This version does not need a new shader pack.

### What's New

- **One-Button Link Play Support:** Link Play over your home network needs **ldn_mitm**, a program by
  [spacemeowx2](https://github.com/spacemeowx2/ldn_mitm). It now comes with PKP2NX. On your Switch,
  open the PKP2NX app, go to **Extras → Link Play Support**, select **Install**, and restart your
  console. That's all. Already have ldn_mitm and Link Play works? You don't need to change anything.
- **Easy Cloud Islands Setup:** If you run your own island server (`pkp2nx-cloud-server`), open the
  PKP2NX app on your Switch, go to **Extras → Cloud Islands → Your Island Server**, and select
  **Find It for Me**. That's all: no files to copy, no hosts file to edit, and no restart. Your server
  needs its latest version for this. If Cloud Islands already works for you, you don't need to change
  anything.
- **Cloud Islands without a Linked Account:** Your console profile no longer has to be linked to a
  Nintendo Account to play on your own island server.
- **Hide the Mods and Cheats Tabs:** Turn off **Extras → Mods and Cheats Tabs** in the PKP2NX app to
  hide the **Mods**, **Cheats**, and **Testing** tabs in the game's Settings. Mods that are on stay
  on. The tabs are shown by default. The desktop app has the same choice under **Settings → Open
  Setup**. It applies the next time the game starts.
- **Quicker Saving:** "Save and continue playing?" now starts on **Yes**. In the game, **Settings →
  Mods → Save now** has three choices: **Off**, **Asks first**, and **Saves at once**.
- **Frame Generation Files on Windows:** The desktop app now makes the frame generation files on
  Windows too, not only on Linux. Go to **Settings → Frame Generation Files** and choose the
  Lossless.dll from your own copy of Lossless Scaling.

### Changed

- **Clearer Picture at Lower 3D Resolutions:** Ground, walls, and other surfaces now keep more of
  their detail when the game is drawn smaller than 1280x720. On our Switch V1, this did not cost any
  speed.
- **Every Mod Starts Off for New Players:** Jump momentum, Camera aim, Inventory sort, and Save now
  used to be on from the first start. New players now choose each one in the game's **Settings →
  Mods**. If you already play with PKP2NX, your mods stay the way they are.

### Fixed

- **Scrolling in the Save Editor:** After you pressed a row, the page could jump back to it and hide
  the rows further down.
- **Long Lists in the Save Editor:** A list with more than one page now ends with a **Next Page** row.
  Before, it just stopped.
- **Box Tabs:** This mod never turned on. It works now: storage boxes get extra pages, and **L** and
  **R** flip through them. If you turn it off, items on the extra pages stay saved, and you see them
  again when you turn it back on. It works offline only.
- **Missing Graphics:** We fixed a fault that could leave parts of the picture missing after the game
  loaded new graphics. We could not make it happen again to prove the fix, so please open an issue
  if you still see it.
- **Prepare Graphics Memory Early:** With this setting on, a check at the start of the game failed
  for no reason.
- **Windows User Names in Other Alphabets:** If your Windows user name has letters such as Cyrillic or
  Japanese, building the game always failed. It works now.
- **Less Memory for the Shader Pack:** The desktop app no longer keeps the whole shader pack, about
  4 GB, in memory while it writes it. This helps computers with 8 GB.
- **USB Copy on Linux:** The progress bar now moves while the app copies over USB. If your Switch
  stops answering, the app now tells you instead of waiting forever.
- **Backups and Restores:** If a restore is cut off, the app no longer forgets that a save still has
  to be put right. Leaving the Saves page while it asks a question no longer risks a crash, and
  unfinished files from the save editor are now cleaned up.

## PKP1.4.2

**This version removes the Fan option.**

You must own the game and supply your own dump. No game data is included.

### How to Update

Back up your save with JKSV first (Homebrew Menu → JKSV → Pokopia → Back Up).

1. On your Switch, open the PKP2NX app and go to **App Settings → Updates**. In PKP1.4, it is
   **This App → Updates**.
2. If updates are off, select **Turn Updates On / Off** first. Then select **Check for Update**.
3. Open the PKP2NX app once after the update.
4. **On a Mac or Linux computer:** Open the desktop app and accept its update.
   **On Windows:** Download the newest desktop app from the [latest release](../../releases/latest) and
   extract it to a new folder. The app's **Update Now** button does not work on Windows yet.

For an older version or game version 2.0.1a, follow the steps for
[PKP1.4.1](../../releases/tag/vPKP1.4.1). This version does not need a new shader pack.

### Fan Option Removed

**Extras → Fan** is gone, and your console controls its own fan again. If you had chosen a fan speed,
the PKP2NX app cleans up the old setting the first time you open it after the update.

## PKP1.4.1

**The three game bugs that Pokopia's own 3.0.1 update fixes are now fixed in PKP2NX for game version
3.0.0. This version also brings smoother frame generation, clearer pictures at a lower resolution,
and an easier save editor.**

You must own the game and supply your own dump. No game data is included.

### How to Update

Back up your save with JKSV first (Homebrew Menu → JKSV → Pokopia → Back Up). Then find your case:

| You Have | What to Do | Computer Needed? |
| --- | --- | --- |
| **PKP1.4** | On your Switch, open the PKP2NX app and go to **This App → Updates**. If updates are off, select **Turn Updates On / Off** first. Then select **Check for Update**. | No |
| **PKP1.3 to PKP1.3.2** | On your Switch, open the PKP2NX app and go to **System → Updates**. If updates are off, select **Turn Updates On / Off** first. Then select **Check for Update**. | No |
| **PKP1.3 to PKP1.3.2, and you use Link Play** | Update on your Switch as above. Then update the desktop app and select **Prepare Pokopia**, then **Copy and Install**. On the Switch, open the PKP2NX app and select **Install**. Do this for every console you play with. | Yes, once |
| **PKP1.2.3 or older** | Follow the [steps for PKP1.2.3 or older](https://pkp2nx.com/install#update-13). | Yes, once |
| **Game version 2.0.1a** | Update the desktop app and select **Prepare Pokopia**, then **Copy and Install**. On the Switch, open the PKP2NX app and select **Install**. | Yes |
| **New to PKP2NX** | Follow [Getting Started](https://pkp2nx.com/install). | Yes |

**To update the desktop app,** open it and accept its update. **On Windows,** download the
newest desktop app from the [latest release](../../releases/latest) and extract it to a new folder
instead. The app's **Update Now** button does not work on Windows yet.

Your save, settings, and finished shader pack are kept.

### Do I Need to Build the Shader Pack Again?

**It is not required, but we recommend it for most players.** It adds **SGSR 1** and
**Catmull-Rom**, and it makes **Bilinear + Sharpening**, the default, really sharpen the picture.
Everything else in this version works without it.

| Your Case | Build Again? |
| --- | --- |
| You use **Prioritize Performance** (the default), or a **3D Resolution** below 1280x720 | **Recommended.** The picture gets clearer. |
| You use **Prioritize Graphics** | **Not needed.** The picture is already 1280x720, so nothing changes. |
| You deleted the shader work folder, or you use another computer now | **Only if you have the time.** Everything is built again, which can take hours. |
| You are new to PKP2NX | **Nothing extra to do.** Your first build includes it. |

1. Update the desktop app. Then open **See Every Step → Shader Pack** and select **Build Again**
   there. The **Title (NSP)** step has a button with the same name; you do not need that one. If your
   pack was built with PKP1.4 and its work folder is still there, only three small shaders are new.
   An older pack takes longer.
2. When it is finished, go back to the first page and select **Copy and Install**.
3. On your Switch, go to **Graphics Settings → Custom → Graphics → Upscaling** and choose the one
   you like best.

### What's New

- **Two New Upscaling Choices:** **SGSR 1** has the sharpest edges when **3D Resolution** is below
  1280x720. **Catmull-Rom** is a little clearer than the game's own way and a little lighter than
  SGSR 1. On our Switch V2, 960x540 with SGSR 1 took 31.1 ms of graphics time per frame. 1280x720
  took 42.8 ms.
- **Complete Save Editor:** **PokoHexNX (Beta)** is now in **Extras** and **Saves**. It
  backs up your save first, then offers to put your changes into the game.
  - **Bag:** Choose any slot, fill the handy bag, and move, swap, or paint items.
  - **Villagers:** Search by name, show one area, or raise everyone's friendship at once.
  - **Upgrades:** Bag size, handy bag, PP, Jump, Strength, Waterfall, and painting.
  - **Collection:** Photo frames, photo filters, and the list of items you have obtained.
  - **Undo:** Press **Y** to take back the last change, or pick one on the **Changes** page.
- **USB Mouse (Experimental):** Connect a USB mouse to the dock and detach both Joy-Con to use it as
  the game's pointer. We have not tested this with a real mouse yet.
- **Fan (Optional):** **Extras → Fan** offers **Quiet**, **Balanced**, and **Cool**, and shows the
  temperature and the fan speed. It is off by default, and it also works in your other games until
  you choose **Console Default**.
- **Clearer Names:** **Picture** is now **Graphics Settings**, **This App** is **App Settings**,
  **Steady Speed** is **Prioritize Performance**, and **Always Sharp** is **Prioritize Graphics**.

### Game Bugs Fixed: The Same Three as Game Version 3.0.1

Pokopia's 3.0.1 update fixes three bugs, and PKP2NX does not support that update yet. We made our own
fixes for all three, so **stay on 3.0.0: you are not missing these fixes.** They are always on, and
there is nothing to set up.

- **Snowflake Party Cooking Pot:** You can cook at it right away. The game used to keep it closed
  until you finished the "Time to Party!" request in Rocky Ridges.
- **Professor's Headpiece:** Professor Tangrowth could get stuck wearing it. If that happened in your
  save, stand next to him and press **Y** to take it off. This works for his other accessories too.
- **Photo Challenge Text:** The English text of the 100,000-point challenge asked for 10,000 points.
  It now shows the right number.

### PKP2NX Fixes

- **Frame Generation:** About half of the extra frames never reached the screen. In our test on a
  Switch V1, 0.2% are lost now. It is still experimental and off by default.
- **Bilinear + Sharpening:** This choice made no visible difference. It now sharpens the picture when
  **3D Resolution** is below 1280x720.
- **Reactions in the Save Editor:** With game version 3.0.0, it listed the wrong reactions. All 71
  are there now, and you can learn them one by one or all at once.
- **Custom:** After you select **Custom**, the app no longer shows another choice as in use.

### Known Issues

- **Frame Generation:** Buttons react a little later while it is on.
- **USB Mouse:** Not tested with a real mouse. If yours does not work, please tell us which one it is.
- **Fan:** Removed in PKP1.4.2.
- **Game Version 3.0.1 and Newer:** Not supported yet. We are preparing PKP2NX for it. Stay on 3.0.0
  for now; its three fixes are already in PKP1.4.1. If you choose a newer update, the desktop app now tells you before it builds anything.
- **Loading Pauses:** The game may pause for about 0.5 to 1.5 seconds when a new area loads.
- **Docked Mode:** We have not tested it ourselves, but a Discord member plays docked for many hours and reports no errors.
- **OLED Models:** Not tried yet. They have the same chip and memory as the Switch V2, so PKP2NX should run the same.
- **Everything Else:** The other known issues of [PKP1.4](../../releases/tag/vPKP1.4) still apply.

### Need Help?

Open an issue on GitHub and attach `/switch/pkp2nx/games/pokopia/logs/last.log`. If the game
crashed, attach `prev.log` from the same folder instead. To return to your previous version,
go to **App Settings → Updates → Undo Last Update** before you select **Keep This Update**.

Thank you to everyone who tested, reported bugs, and sent logs.

## PKP1.4

**Happy holidays from PKP2NX!** This is our biggest update yet, just in time for some cozy
winter building.

You must own the game and supply your own dump. No game data is included.

PKP2NX has been rewritten for Pokopia, both apps have been redesigned, and you can now
manage your saves and install the game without extra tools. This list covers everything
since PKP1.3.2, including the test builds.

### How to Update

1. **Back up your save** with JKSV (Homebrew Menu → JKSV → Pokopia → Back Up).
2. **On your Switch:** Open the PKP2NX app, then go to **System → Updates**.
3. **On a Mac or Linux computer:** Open the desktop app and accept its update.
   **On Windows:** Download the newest desktop app from the [latest release](../../releases/latest) and
   extract it to a new folder. The app's **Update Now** button does not work on Windows yet.
4. **If you use Link Play:** In the desktop app, select **Prepare Pokopia**, then **Copy and
   Install**. Next, open the PKP2NX app on your Switch and select **Install**. Do this on every
   console you play with. Consoles with the old title cannot see consoles with the new one.

Your save, settings, and finished shader pack are kept. You do not need to rebuild the
shader pack.

**Going back to an older desktop app?** After you build shaders with PKP1.4, the desktop app
from PKP1.3.2 or older cannot read the shader work folder, so its next shader build starts
from the beginning. Your finished shader pack and your Switch are not affected. The
[usage guide](docs/usage.md#shader-pack) explains how to convert the folder back first.

**Updating from PKP1.2.3 or older?** Follow the
[PKP1.3 steps](https://pkp2nx.com/install#update-13) once first.

### The Rewrite

PKP2NX began on Ounce2NX, which supports many games. For PKP1.4, we rewrote it as our own
code, made for Pokopia only:

- **Everything Was Covered:** This includes the part that runs the game, the mods, the Switch
  app, the desktop app, and the shader tools.
- **Many Hidden Bugs Fixed:** Going through all of the code uncovered problems nobody had
  reported yet. The ones you may have noticed are listed under Fixes.
- **A Better Base for Updates:** Code made for one game is easier for us to fix and improve.
- **Same Game, Same Save:** The game should play just as it did before. If something feels
  worse, please let us know.

Thank you to traumzip and everyone who contributed to
[Ounce2NX](https://github.com/traumzip/Ounce2NX), the foundation PKP2NX was built on. Its
license notice is still included with every download.

### What's New

- **New Look:** Both apps have a new design with light and dark modes. The desktop app's first
  page shows your next step.
- **Saves Page:** Back up, restore, and delete saves on your Switch without another app. Your
  current save is backed up before every restore. The desktop app can also copy backups to
  your computer.
- **Built-In Installer:** The PKP2NX app installs the title made by your desktop app, so you no
  longer need a separate installer.
- **Loading Screen:** Choose Ditto, Light, Dark, or Off instead of a black screen at startup.
- **Skip the Title:** Go straight to your save. This is off by default in the Mods tab.
- **Version Check:** The PKP2NX app warns you when the app and the game are on different
  versions, and **Check for Update** brings them back in sync.
- **Frame Generation (Experimental):** It now works with the current Steam version of Lossless
  Scaling. You need your own copy and a Linux computer to prepare it.
- **New Save Editor Layout (Experimental):** The player, bag, villagers, moves, wheels, and
  catalog each have their own page. Items and villagers are now listed by name.

### Performance

- **4th CPU Core Sharing (Optional):** The game can now use the fourth processor core for its
  background work. The frame rate rose by about 5% on our Switch Lite and Switch V1, both
  overclocked to CPU 1224 MHz and GPU 845 MHz. It is off by default. In the PKP2NX app, go to **Extras →
  Memory and CPU** and set **4th CPU Core** to **Shared with the Game**. We have not tested it
  with Link Play yet.
- **Lighter Shaders (Optional):** Shaders are the small programs that draw the game. This
  setting uses edited copies of three of them (fog, menus, and shadows) that skip work you
  cannot see. With shadows turned off, our Switch Lite needed about 8% less graphics time per
  frame. With shadows on, we measured no higher frame rate. It is off by default. To use it, turn on
  **Picture → Lighter Shaders**. It needs a shader pack built with PKP1.4, so you can skip it
  if you already have a pack. [More about it](docs/settings.md#lighter-shaders).
- **Faster Startup:** After the first launch, a Switch Lite reached the title screen in about
  74 seconds, down from 112.
- **Faster Shader Builds:** Builds took about 40% less time on a small Windows laptop with four
  processor threads.
- **Lighter on Your Computer:** Shader builds leave memory and processing power for your other
  programs, and they wait when memory runs low.
- **Less Disk Space on exFAT Drives:** Shader work files use about 8 GB, down from as much as
  60 GB.
- **Measured Settings:** The [settings guide](docs/settings.md) now shows how each major
  graphics setting affected the frame rate on a Switch Lite, so you can choose what suits you.
  The recommended clock speeds are updated from the same kind of tests.

### Changes

- **Clearer Settings:** Each setting explains what it does and, where we measured it, how it
  affects performance.
- **Complete the Catalog:** This is now four separate options: recipes, Pokédex, habitats, and
  cooking.
- **Learn All Moves:** This now includes Strength, as well as Waterfall once you know Surf.
- **Building Time Skip:** This option has moved to the Cheats tab.
- **Simpler Desktop Setup:** The Setup page shows only what you need. The Dump page lists
  recommended clock speeds for optional overclocking.
- **Desktop App Updates:** The app now checks for updates only when you ask. To check
  automatically, turn on **Check at Start** in Settings.

### Fixes

#### In the Game

- **Crafting Range** now counts items in the Portal Pod at any distance (#19).
- **Refill PP** now restores PP to your actual maximum.
- **Add Item** now uses only unlocked bag slots. Recipes are labeled so you can tell them apart
  from items with the same name.
- "Save" no longer replaces "Search" in the Pokédex and crafting search (#18).
- With **Frame Generation** on, the game no longer waits for the SD card once a minute.
- **Inventory Auto-Sort** now stays on after you enable it.
- Setting **Texture Detail** to Full no longer causes the game to get stuck on the loading screen.
- Choosing **Game's Own** weather now stops rain you turned on earlier.
- The Sound tab has its correct name and icon again, and the game's own handy bag setting has
  returned.

#### In the Desktop App

- The app now accepts a 3.0.0 update stored separately from the base game.
- If the connection drops while copying, the copy continues where it stopped.
- Missing tools, such as ffmpeg, are restored when the app starts.
- Error messages now clearly explain a full SD card or an incorrect password.
- The window now fits on small laptop screens.
- **Windows:** We said here that the app can now install its own updates. That was wrong: the
  **Update Now** button still does not work on Windows.
- **Mac:** Buttons such as **Choose Keyset** and **Extract a NUP** now open the file window.
- Setup no longer lists developer tools that players do not need.
- Copied activity logs no longer include the name of your home folder.

### Known Issues

- **Frame Generation:** Many of the extra frames never reach the screen, so motion is less smooth
  than it should be. It is still experimental and off by default.
- **Custom Picture Settings:** After you choose **Custom**, the app may still show **Steady
  Speed** as in use. Your settings are saved and work. Only the label is wrong.
- **Loading Pauses:** The game may pause for about 0.5 to 1.5 seconds when a new area loads.
- **Save Editor:** It is hard to find. Go to **Saves**, select a backup, and then choose **Edit a
  Copy of It**. To play with your changes, restore the edited copy. The editor is experimental. It
  changes a copy of your backup, never the original, but you should keep a JKSV backup as well.
- **Loading Screen:** The Ditto, Light, Dark, and Off choices are far down the **Extras** page,
  under **Loading Screen**.
- **Firmware 19.0.1:** The game may stop at startup. Updating to 22.5.0 fixed this on the console
  we tested. Before updating, make sure your version of Atmosphère supports the new firmware.
- **Firmware 20.5.0:** Consoles on this version cannot connect to a console on 22.5.0 for Link Play
  or Cloud Islands.
- **Link Play:** We have tested only two consoles on the same home Wi-Fi network using `ldn_mitm`.
- **Docked Mode and OLED Models:** These have not been tested.
- **Consoles Modified With 8 GB of Memory:** These have not been tested. **Extra Memory** is off by
  default. If you have one of these consoles, please send us your log.
- **Game Version 2.0.1a:** Mods, extra settings tabs, and updates on the console require version
  3.0.0.
- **Mac:** The Mac app gets little testing. The file window fix above has not been tried on a Mac
  yet.

### In Progress for PKP1.4.1

- **Smoother Frame Generation:** A fix is being tested on our consoles.
- **Custom Picture Settings:** Fixed and working on our Switch V1.
- **Easier Save Editor:** It gets its own place in **Extras** and fewer steps.
- **Clearer Names:** **Picture** becomes **Graphics Settings**, and **This App** becomes **App
  Settings**.
- **Better Upscaling:** We are looking for a lighter method with a cleaner picture.
- **Mouse Support:** We are working on using a USB mouse in the game while the console is in its
  dock.

Plans can change before release.

### Need Help?

Open an issue on GitHub and attach `/switch/pkp2nx/games/pokopia/logs/last.log`. If the game
crashed, attach `prev.log` from the same folder instead. To return to your previous version,
go to **This App → Updates → Undo Last Update** before you select **Keep This Update**.

Thank you to everyone who tested builds, reported bugs, and sent logs this year. Have a safe
and happy holiday season!

## PKP1.4-pre3

The third test build of PKP1.4. You must own the game and supply your own dump. No
game data is included. Everyone else can stay on PKP1.3.2.

### How to update

1. **Back up your save with JKSV first** (homebrew menu → JKSV → Pokopia → back up).
2. On the Switch, open the PKP2NX app, switch **Test builds** on, then **System →
   Updates**. From PKP1.3 or newer your shader packs stay.
3. **Desktop app:** download it below, or press **Check for updates** in its Settings
   with **Test builds** on.
4. **Only if you use Link Play and come from PKP1.3.2 or older:** build the title once
   more and install it on every console that plays together (see PKP1.4-pre1).

### Added

- **A warning when the PKP2NX app and the game are different versions**, for example when
  only the app was replaced. **Check for update** then brings both to the same
  version; before, it stopped there. Tried on a Switch V2.
- **Learn all moves** also teaches Strength, and Waterfall once you know Surf
  (issue #4). Tried on a Switch V2 with game version 3.0.0.
- **Loading screen: Ditto, the new default.** The game's own loading screen, from the
  first second of the start. Your Switch saves it from the game the first time you
  load a world, and shows it from the next start on; until then you see Light. If you
  have changed a setting before, your choice stays: pick **Ditto** under **Loading
  screen** in the PKP2NX app, or on the desktop app's Setup page.
  No picture of the game is in PKP2NX. Tried on a Switch V1, V2 and Lite.

### Fixed

- **Updates page:** closing the game from the HOME menu after an update no longer
  reads as if the game had not started, and the line is right at once after **Keep
  this update**. Tried on a Switch V2.
- **"Save" no longer shows up on other screens.** Once the pause menu had been
  open, the Pokedex and the crafting search showed "Save" where "Search" belongs
  (issue #18). Only the name and the button picture were wrong: nothing was saved
  from there. Tried on a Switch V2 with game version 3.0.0.
- **Desktop app: "Change the work folder…" offers the right folder.** It opened one
  level too deep; choosing that folder as it was made a half-built shader pack or
  movie pack seem lost.
- **Desktop app: clear messages** for a console address that is not valid and for
  "Remove…" with nothing selected.
- **Desktop app on Linux: Browse opens in your home folder** when nothing was
  chosen before, not in the app's own folder. The same for saving the activity.

## PKP1.4-pre2

The second test build of PKP1.4. You must own the game and supply your own dump. No
game data is included. Everyone else can stay on PKP1.3.2.

**Building the shader pack no longer fills an exFAT drive.** The desktop app kept
nearly 500,000 small files, which took up to 60 GB on such a drive; it is about 8 GB
on every drive now.

### How to update

1. **Back up your save with JKSV first** (homebrew menu → JKSV → Pokopia → back up).
2. **Desktop app:** download it below, or press **Check for updates** in its Settings
   with **Test builds** on.
3. On the Switch, open the PKP2NX app, switch **Test builds** on, then **System →
   Updates**. From PKP1.3 or newer your shader packs stay.
4. **Only if you use Link Play and come from PKP1.3.2 or older:** build the title once
   more and install it on every console that plays together (see PKP1.4-pre1).

**Is a shader build running in PKP1.3.2? Let it finish first.** You do not need to build
your shader pack again for this version. If you do, the shaders are translated once
more; the finished ones are kept.

### Fixed

- **The shader work folder is much smaller on exFAT drives.** The next time you
  build the shader pack, the app puts the old small files together by itself,
  and it can be stopped at any time. In our test with a full folder of 131,514
  shaders the pack came out exactly the same, also on an exFAT drive (a drive
  image on Linux). Not tried yet on a physical exFAT drive, on Windows, on a Mac
  or with a console: please tell us how it went.
- **Writing the shader pack** needs less memory.
- **Save editor on 3.0.0:** all items count as obtained when you mark them (the
  list stopped at 4,600 of 6,000), and photo frames and filters are found.

### Changed

- **The desktop app's Setup page is much shorter.** It shows your keys file, the
  folder for shader work and anything that is missing. Switch it from **Normal**
  to **Dev** at the top right to see every part again. The **Loading screen**
  choice moved there from the Console page and shows its pictures.
- **The Games page is now called Dump.** It also shows the recommended clocks,
  with a link to the Horizon OC guide. Overclocking stays optional.
- **The desktop app looks for updates only when you ask.** **Check at start** is off
  now, also if you never touched it; switch it on in Settings → Updates.
- **An older desktop app cannot read the new work folder.** After a shader build with
  this version, going back means that a later shader build starts from the
  beginning. Your finished pack and your Switch are not affected. How to turn the
  folder back first is in [docs/usage.md](docs/usage.md#shader-pack).

## PKP1.4-pre1

A test build for everyone who wants to try the next version early. You must own
the game and supply your own dump. No game data is included. Everyone else can
stay on PKP1.3.2.

**The rewrite.** PKP2NX has been written again for Pokopia only, as our own code:
the runtime, the settings app, the desktop app and the tools. What still equals
Ounce2NX's text is mostly names, addresses and license texts that have to be the
same; its credit and its license notice stay. It should play as before. Anything
that does not is a bug we want to hear about.

### How to update

1. **Back up your save with JKSV first** (homebrew menu → JKSV → Pokopia → back up).
2. On the Switch, open the PKP2NX app, switch **Test builds** on, then **System →
   Updates**. From PKP1.3 or newer this needs no PC, and your shader packs stay.
3. **Only if you use Link Play:** build the title once more with the desktop app and
   install it on every console that plays together (see *Changed* below).

If you run the shader build again in the desktop app, it translates the shaders
once more first. Finished shaders are kept.

**Please send your log** if something is worse than before:
`/switch/pkp2nx/games/pokopia/logs/last.log` (and `prev.log` after a crash), in the
issues here on GitHub. **Undo last update** in the PKP2NX app brings the previous
version back.

### Added

- **A loading screen**, light or dark, in place of the black screen while the
  game starts. Choose it under Extras in the settings app or on the Console
  page of the desktop app; *Off* leaves the game's own. The pictures are our
  own.
- **A shorter start.** The first start writes down which game files it reads;
  from the second on they are read ahead. On a Switch Lite the title came after
  about 74 seconds instead of about 112.
- **Skip the title** (Mods tab, off by default): after the game starts, the
  title screen continues your save without a press of A.

### Fixed

- **Mods tab:** Inventory auto-sort can be turned on again; it fell back to Off
  and was never saved. Turning Save now off also takes "Y Save" out of the
  pause menu. Inventory sort's text says what it does.
- **Save editor:** saving a changed backup failed on the console ("Could not
  name the new backup").
- **Settings app:** going up a long list (the save editor's most of all) moves
  one row per press again, and the chosen row stays on the screen.
- **The game's Settings on 3.0.0:** the tab with the volumes is called Sound
  again and has its speaker; it said Screen, and our Mods tab had the speaker.
- **The game's own switch for the handy bag** (3.0.0) is back in the game's
  Settings; our tabs hid it. The graphics setting 3.0.0 added stays hidden: it
  has not been tried on a Switch 1 yet.
- **Time travel:** the title's "(-) Settings" no longer stays on the screen in
  the world.
- **Desktop app:** a dump with an update merged into the base game shows its
  version instead of "The base game".
- **Desktop app: 3.0.0 as a separate update was refused.** A `.nup` or dump
  folder with the base game and the 3.0.0 update beside it (with or without
  DLC) said "the profile is made for version 3.0.0 (the base game)". The app
  now knows 3.0.0 by the game's code: merged into the base game or as an
  update, under any update number, with or without DLC, as a `.nup` or as
  folders. Nothing is copied or built again for a game that already works.
- **Building from source** on a system whose home folder is a link (Bazzite,
  Fedora Atomic): the shader translator lost 1,681 of the game's 131,505
  shaders ("N shaders failed"). The downloads here were not affected. If yours
  was built that way, build the shader tools and the shader pack again.

### Changed

- **Complete the catalog** (Testing tab) is four rows now: recipes, Pokedex,
  habitats and cooking, each on its own (asked for in #4).
- **Building time skip** moved from the Testing tab to the **Cheats** tab, after
  a player's report that it works.
- **Link Play uses the game's own network id.** The title now lists the id
  the game passes for local wireless (0x0400A3A01EE4C000) in its first slot,
  as the profile always asked: the NSP tool used to overwrite every slot with
  the PKP2NX title ID. This lets consoles meet other clients that speak the
  `ldn_mitm` protocol on the same home Wi-Fi. **Rebuild the title once and
  install it on every console that plays together:** a console with the old
  title and one with the new title do not see each other in Link Play.

## PKP1.3.2

You must own the game and supply your own dump. No game data is included.

**Community language packs, Mystery Gift from your own gift files, new testing
cheats, a check for unfinished dumps, more from Learn all moves, and a
Community link in both apps.** Nothing to rebuild: the Switch side
installs on the Switch, and the desktop app updates itself.

### How to update

First, back up your save with **JKSV** (homebrew menu → JKSV → Pokopia → back up).

**From PKP1.3 or newer:** on the Switch, open the PKP2NX app, **System →
Updates**. Start the desktop app and accept its update too, for the dump check.

**From PKP1.2.3 or older:** follow the
[PKP1.3 steps](https://pkp2nx.com/install#update-13) once, with the desktop app.

### Added

- **Community language packs.** A fan translation made as a RomFS mod can be
  copied to `/switch/pkp2nx/games/pokopia/langpack/`: its files are used in
  place of the game's own, which stay as they are. A pack made for another
  game version is refused, and the game's settings (**Details**) say why.
  PKP2NX ships no translations. **Not tested on a console by the PKP2NX
  developers: players test it**, please report how it goes. See
  [docs/language-packs.md](docs/language-packs.md).
- **Mystery Gift from your own gift files.** With **Online events** on, gift
  files you obtained yourself and copied to
  `/switch/pkp2nx/games/pokopia/gifts/normal/` are handed to the game as its delivery
  cache, so its Mystery Gift screen can read them. PKP2NX contains no gifts.
  **Not tested on a console by the PKP2NX developers: players test it**,
  please report how it goes. See `docs/usage.md`, "Mystery Gift from your own
  gift files".
- **Two new testing rows** in the Testing tab (issue #4): **Unlock emotes and
  photo styles** (every emote, photo frame and filter) and **Complete the
  catalog** (recipes, Pokedex, habitats and cooking). Each sets only what the
  game's own tables list, and emotes are learned through the game's own
  learner. Game 3.0.0 only. Back up your save first. Built, not yet run on a
  console.
- **Copy to the console checks the dump first.** For the 3.0.0 dump, a
  `romfs` folder with fewer than its 45 files, or under 99% of its 7.65 GiB,
  is refused before anything is copied, with a message that says how many
  files it found. Before, a dump that never finished was copied as it was, and
  the game showed a black screen and went back to the Home menu (issue #2).
  Nothing changes for a complete dump. The check was tested on its own with
  made-up files and a real dump, not yet through the desktop app's Copy button.
- **Community link.** The desktop app's Settings has a Community section with
  a **Join the Discord** button, and the Switch settings app shows the server's
  address, discord.pkp2nx.com. Built, not yet run on a console.

### Changed

- **Unlock all recipes** is now part of **Complete the catalog**, so the
  Testing tab fits on two pages.
- **Learn all moves** (Testing tab) now also unlocks Jump, Liquid Absorption
  (after Water Gun), and Dive (after Surf), plus the food boosts of Leafage,
  Cut, Water Gun, Rock Smash, and Surf, each once its move is learned. Before,
  it learned the moves only (issue #4). Back up your save first. Built, not yet
  run on a console.
- **Testing features writes a log.** While the Testing tab's **Testing
  features** switch is on, the game writes a log at **Normal**, even when
  **Log detail** is Off, so every Testing report can include one. It starts at
  the next game start, or within about a second when you turn the switch on in
  the game. Your Log detail choice stays as it is, and the settings app's Log
  detail row says when this applies. Built, not yet run on a console.

## PKP1.3.1

You must own the game and supply your own dump. No game data is included.

**Link Play between two Switch consoles, and Building time skip for buildings
that take a day.** Nothing to rebuild: this update installs on the Switch.

### How to update

First, back up your save with **JKSV** (homebrew menu → JKSV → Pokopia → back up).

**From PKP1.3:** on the Switch, open the PKP2NX app, **System → Updates**. Or
start the desktop app and accept the update. Nothing to rebuild or reinstall.

**From PKP1.2.3 or older:** follow the
[PKP1.3 steps](https://pkp2nx.com/install#update-13) once,
with the desktop app. They rebuild the title so your save can grow, and they install
PKP1.3.1 directly. The Switch's Updates page offers PKP1.3.1 too, but it cannot
rebuild the title, so the save would keep its old 64 MiB limit.

### Fixed

- **Link Play between two Switch consoles.** hacBrewPack, the tool that packs
  the title, writes the title ID into the title's local wireless list in place
  of the game's ID. The runtime then left the network unnamed, consoles could
  not find each other, and every log said "local wireless: installed ID
  mismatch. Check the PC title build before reinstalling." The runtime now uses
  the ID the title lists, which is the same on every console. No reinstall.
  Tested on a Switch Lite and a Switch: one visited the other's island.
- **Building time skip** (Testing tab) left buildings that take a day or
  longer alone, such as the Gray Hut (issue #4); the log said "length not
  readable, left alone". It now finishes the build time of any started
  building. Tested on a 15-minute building, not yet on a full-day one: if one
  does not finish, please send your log
  (`/switch/pkp2nx/games/pokopia/logs/last.log`).

## PKP1.3

You must own the game and supply your own dump. No game data is included.

**This update lets your save grow as the game needs, instead of stopping at
64 MiB** (the cause of saves failing once full, issue #5). The new sizes are
part of the installed title, so you rebuild the title once with the desktop app
and install it again. Your save is kept. The Switch's Updates page
cannot do this part on its own: it says the update needs the PC.

### How to update

First, back up your save with **JKSV** (homebrew menu → JKSV → Pokopia → back up).

**Desktop app, PKP1.2.3 or newer (Windows, Linux, Mac)**

1. Start the app. It offers PKP1.3: accept, and it restarts by itself. (No
   offer? **Settings → Updates**.)
2. Open **Games → Pokopia**. The **title** step shows as not done: build it.
3. Press **Copy the title only** (or copy everything).
4. On the Switch, install `/switch/pkp2nx/install/Pokopia.nsp` with your NSP
   installer (DBI: Browse SD card → switch → pkp2nx → install), then start the game.

**Desktop app older than PKP1.2.3**

Download the app for your system from this release (the table below), start
it, then steps 2 to 4 above.

**Switch only**

**System → Updates** shows that this update needs the PC. Follow the desktop
app steps once; later updates install on the Switch again.

**Command line**

`git pull`, `make game PROFILE=games/pokopia`, then
`python3 -I scripts/sdftp.py push-settings` and
`python3 -I scripts/sdftp.py push-game games/pokopia`, and install the title as in step 4.

**New players** need nothing extra: the setup steps build the title with the fix.

### Fixed

- **Save size** (issue #5). The title gave the game a 64 MiB save that could
  never grow, so saves failed once it was full. It now gets the game's own
  sizes: a 198 MiB save that the game may grow up to 2640 MiB as it needs.
- **Less memory while loading and saving.** The game reads its save into a
  220 MiB buffer; the runtime now sets aside memory only for what the file holds.
- **Text speed** (Testing tab) did nothing: it was left out of the build.
- **Faster walking and Longer days** (Testing tab) never applied in single
  player: they took a flag set in single player for Link Play. They now read the
  Link Play flag the way the game does.
- **Copying to the Switch over FTP** no longer stops on "File exists" with some
  FTP apps.

### The Testing tab

The in-game **Settings → Testing** tab from the test builds stays, and all of it
is **off by default**: nothing changes until you switch on **Testing features**.
Its rows: Building time skip, Finish crafting now, Auto-stack, Unlock all
recipes, Weather, Text speed, Time of day, Faster walking, Complete item list,
Learn all moves, Max friendship, Longer days and Add an item. Back up your save
with JKSV before using them, and send your log (`/switch/pkp2nx/games/pokopia/logs/last.log`)
with any report.

### Also new since PKP1.2.3

Everything from the test builds PKP1.3-pre1 and pre2 (full lists in
CHANGELOG.md): the
Testing tab, save editor additions (move and reaction wheels, Dive and food
boosts, single catalog entries), Building time skip for every started
building, the Mac ffmpeg fix (issue #3), and the old Y-Y building skip removed.

## PKP1.3-pre2

A pre-release for public testing. You must own the game and supply your own
dump. No game data is included. Consoles on PKP1.2 or newer with **Test builds**
on get it in the Switch settings app (System → Updates); everyone else can stay
on PKP1.2.3. Seven new rows join the in-game Settings **Testing** tab (off until
you switch **Testing features** on), and Building time skip now works for every
building that has started.

**Testers, please:**

- **Always back up your save with JKSV first**, every time, and above all on the
  save you play every day. Several of these rows change your save for good.
- **Send your logs** with every test, whether it worked or not:
  `/switch/pkp2nx/games/pokopia/logs/last.log` (and `prev.log` after a crash).
  Each Testing row writes what it did there, so the log shows what happened.
  Report in the project's GitHub issues; "worked,
  nothing odd" helps too.

### Added

- **Text speed** (Testing tab): message text appears faster letter by letter: **Game's own** (the default), **Fast**
  (x2), **Faster** (x4) or **Instant**. Only the letter-by-letter reveal changes: each message still waits for your
  press and nothing is skipped. It only changes how this console draws text, so it is fine in Link Play. Game 3.0.0.
- **Time of day** (Testing tab): pick an hour (Game's own, then every hour from 6:00) and the game's clock moves on to
  it when you leave Settings and stay on the pause menu (the game saves and reloads, as with the Time tab's travel); if
  that hour has passed today, it is the next day's. The Time tab shows the result, and its Back to real time undoes it.
  Single player only.
- **Faster walking** (Testing tab): a slider that makes you walk and run faster on the ground: the game's own speed,
  or 125, 150, 175 or 200%. Off by default, set when you leave Settings. It does nothing during Link Play. Found by
  reading the game 3.0.0 code; not yet tested on a console.
- **Complete item list** (Testing tab): **Use now** marks every real item (one with a name in the game's language)
  as obtained in the game's item list, as picking it up on your island would; nothing goes into the bag and no
  recipes are learned. Shows **Done** or **No change**. Single player only, not on Cloud Island; keep a save backup.
  Found by reading the game 3.0.0 code; not yet tested on a console.
- **Learn all moves** (Testing tab): move it to Use now and you learn every move ability you do not know yet, through
  the game's own learner (Surf and Glide also get their permission). Only real moves are learned; unused ids are left
  alone. Shows Done or No change. Single player only. Found by reading the game 3.0.0 code; not yet tested on a
  console. Keep a save backup.
- **Max friendship** (Testing tab, cheat): move it to **Use now** and every creature you have already met that is
  loaded nearby gets full friendship (the highest the game allows for that creature), raised through the game's own
  friendship code so its level-up steps happen as usual. Creatures you have not met, and those not nearby, are never
  touched: go near others and use it again. Shows **Done** or **No change**. Single player only, not on Cloud Island.
  Game 3.0.0, found by reading its code; not yet tested on a console. Keep a save backup.
- **Longer days** (Testing tab): a slider that makes the in-game day last longer: the game's own, or 1.5x, 2x or 3x.
  The game's clock runs that much slower, so everything that follows it (the sky, the day counter, building timers)
  takes longer in real time too. The clock only ever moves forward: switching it on, off or to another speed makes no
  jump. Setting it back to the game's own keeps the time reached; the Time tab shows the difference and its Back to
  real time catches up. Off by default, set when you leave Settings; normal speed at the title and during Link Play,
  and not kept when PKP2NX restarts. Not yet tested on a console.

### Changed

- **Building time skip** (Testing tab, issue #4) now skips the build time of every building whose construction has
  started, also while its builder is away: the building then finishes as soon as its builder is back at work. A
  building still waiting for its materials or its creatures is left alone. The row now says what happened (**Done**,
  **Done; needs a builder**, **Not started yet**, **Already finishing**, **Nothing being built**), and the log has a
  line for each building in progress, so a report shows why.

## PKP1.3-pre1

A pre-release for public testing. You must own the game and supply your own
dump. No game data is included. Consoles on PKP1.2 or newer with **Test builds**
on get it in the Switch settings app (System → Updates); everyone else can stay
on PKP1.2.3. The new mods and cheats are in a new **Testing** tab of the in-game
Settings, off until you switch **Testing features** on: please report what works
and what does not in the issues, and keep a backup of your save.

### Added

- **Save editor: moves, wheels and boosts.** A new screen (Moves and reactions, then **Wheels, Dive and
  food boosts**) sets the order of the move wheel and the reaction wheel, unlocks Dive, Liquid absorption
  and the food boosts, and learns one move at a time. A move or reaction already on a wheel swaps places.
  Wheel changes show as their own lines in the change list. Move names come from your game files.
  Game 3.0.0 saves; not yet tested on a console.
- **Save editor: single catalog entries.** Each catalog list (Pokedex, Habitats, Recipes, Cooking) has
  a **choose single entries** screen that unlocks one entry at a time by name (Pokedex and Habitats can
  also mark one as seen or found only), with **Take back last unlock**. PokoHex has no way to lock one
  entry again, so there is none here. Not yet tested on a console.
- **Testing tab** in the in-game Settings: new mods and cheats go here, behind its own
  **Testing features** switch (off by default), until reports show they work. Keep a backup of your save.
  The cheats here are single player only (refused in Link Play and at the title); the **Cheats** tab's
  item editor keeps the stack counts. With the switch on, the tab shows:
  - **Building time skip** (issue #4): move it to **Use now** and every building under construction with a
    builder at work is finished at once, with the game's own finishing steps. The row then shows **Done**
    or **No change**. Not prone to crashes so far. Game 3.0.0 only; during Link Play only the host can use it.
  - **Finish crafting now**: move it to **Use now** and every item-making job in progress is sped up, so
    the game's own timer finishes it a moment later. Your own jobs only; game 3.0.0 only; during Link Play
    only the host can use it.
  - **Auto-stack** (off by default): each time the bag or a container screen opens, the game's own sort
    tops up partial stacks of the same item. It also puts the bag in the game's sort order, as Inventory
    auto-sort does. It works only while Testing features is on.
  - **Unlock all recipes** (cheat): move it to **Use now** and every recipe you do not know yet is learned
    at once. Only recipes the game has are learned: the unused recipe numbers in the save are left alone.
  - **Weather** (cheat): pick a weather and it is set when you leave Settings, and held until you pick
    **Game's own** or switch Testing features off. **Rain (3)** brings rain; **Clear (1, 2, 4)** showed no
    weather in the first console test. How the game takes the weather back still needs reports.
  - **Add an item** (cheat): **Item list** picks a page of items, **Item to add** the item by name, **Add
    count** how many; they go into your bag when you leave Settings (existing stacks are topped up first).
    Only items the game has a name for are offered.

### Fixed

- **Mac: "ffmpeg with VP9: Not found" with ffmpeg installed** (issue #3). Opened from Finder, the desktop
  app only searched the folders macOS gives apps, not Homebrew's (`/opt/homebrew/bin`, `/usr/local/bin`)
  or MacPorts' (`/opt/local/bin`), so an ffmpeg that works in Terminal was not found. The app now looks
  there too.

### Removed

- **Skip building time (Y-Y)**, the opt-in shortcut marked buggy. Building time skip replaces it; an
  old `skip_build` line in `mods.ini` does nothing.

## PKP1.2.3

You must own the game and supply your own dump. No game data is included.

**The game's own icon, and a desktop app that updates itself.** Mostly from players' reports (thank you).

### Fixed

- **The game's own icon is used by itself.** When no icon is chosen, the title now takes the
  game's own icon from your dump: unpacking a NUP saves it next to the dump as `icon.jpg` (or
  `icon.png`), and an `icon.jpg` you already keep beside your dump counts too. No more gray "?"
  for a title built without choosing a picture. A picture you chose yourself always wins.

- **Copy what changed no longer takes the movie pack off the console when its file is gone from the PC**
  (for example after deleting the work folder). The console keeps its copy, and the step says it is
  not on this PC anymore but your Switch has it. Only a movie pack you stop using comes off.

### Improved

- **The desktop app updates itself.** It checks for a new full release when it starts (Settings,
  **Check at start**, turns this off) and asks before installing. Each download is checked against
  the release's checksum list, signed with the same key as the console's updates, then the app
  closes, installs it and starts again. Your settings and games stay, and the previous version is
  kept. Test builds are never installed by themselves: Settings offers them by hand when **Test
  builds** is on. This works from PKP1.2.3 on, so download 1.2.3 itself by hand once.

- **Icons from WebP, HEIC and AVIF pictures.** Phones and browsers often save these, even with a
  .jpg name. The app now converts them with ffmpeg (the one the Windows app brings, or yours on
  Linux and Mac). Without ffmpeg it says to save the picture as JPG or PNG instead.
- **A deleted work folder no longer looks broken.** The Shader pack and Movie pack steps say your
  Switch keeps the packs copied before, so only the title needs building again.
- **Release notes say how to update** (System → Updates on the Switch).
- **Copy the title only.** A new button on the Title step sends just the title (with its small
  settings app), for example after choosing a new icon, without touching the packs on the console.

- **The title step warns when no icon is chosen.** PKP2NX brings no cover art, so a title built
  without a picture shows a gray "?" on the home screen. The step now says so before you build.
- **Game settings and icons survive a missing earlier app.** When the desktop app moves to a new
  version and the earlier version's files are gone, it takes the games' paths and icon from the
  newest other copy it downloaded, instead of starting empty.

### Do I need it?

**Update if any of these is true:**

- Your game shows a gray "?" instead of its picture on the Switch home screen.
- You want the desktop app to update itself from now on. PKP1.2.3 is the last version you download
  by hand.
- You are new to PKP2NX.

**You can skip it if** your game already shows its picture and everything works. The game itself did
not change, and you can update any time later.

**Fixing the gray "?" after updating:**

1. In the desktop app, open your game and click **Build again** on the Title step.
2. Click **Copy the title only**.
3. On the Switch, install the new NSP from `/switch/pkp2nx/install/` over the old one.
4. Clear the icon cache: PKP2NX app, **System**, **HOME menu icons**.

## PKP1.2.2

You must own the game and supply your own dump. No game data is included.

**Smoother setup and updates.** Two fixes, both found thanks to a player's reports (thank you):

- **The Switch's Updates page works after a desktop install.** On a game installed with the desktop
  app, **System → Updates → Check for update** stopped with "PC needed. Check the Atmosphere
  override folder." It now goes ahead (it makes that folder itself).
- **ffmpeg comes with the Windows app.** Pokopia has two movies that are too big for the Switch 1,
  so the desktop app shrinks them once (the **Movie pack** step). That needs a free program called
  ffmpeg, and setting it up on Windows was the hardest part of the setup. The Windows app now brings
  its own: there is nothing to install and no PATH to set up.

### Do I need it?

- **New to PKP2NX, or you never made the movie pack:** yes, especially on Windows.
- **The Switch's Updates page said "PC needed. Check the Atmosphere override folder.":** yes. Install
  PKP1.2.2 once with the desktop app (**Copy to the console**); later updates then work from the
  Switch.
- **Already playing fine, with your movie pack made:** no need to update right now. Your movie pack
  stays as it is, and the game itself did not change. You can update any time later.
- **Linux and Mac:** nothing changes for the movies. You still install ffmpeg once: the
  movie guide (`docs/movies.md` in this project, also linked from pkp2nx.com/help) shows how,
  click by click.

### How to update

1. Download the desktop app for your computer from the list below, or from
   [pkp2nx.com/install](https://pkp2nx.com/install).
   - **Windows:** unzip `PKP2NX-windows-x86_64.zip` to a short folder such as `C:\PKP2NX-1.2.2`
     and run `bin\pkp2nx-gui.exe`.
   - **Linux:** use the new `PKP2NX-x86_64.AppImage` in place of your old one.
   - **Mac:** use the new `PKP2NX.app` from `PKP2NX-macos-arm64.zip` in place of your old one.
2. Open it. It sets up its new tools by itself the first time; your keys, console connection and
   games come along.
3. **New players:** follow the steps on **Games → Pokopia**. At **Movie pack**, click
   **Re-encode movies**. On Windows, **Setup** already shows **ffmpeg with VP9: Ready**.
4. **The Switch side:** the next **Copy to the console** brings PKP1.2.2 to your Switch. It only
   changes the version number and one message in PKP2NX Rescue, so if you skip updating, your Switch
   is fine as it is.

### If something goes wrong

- **Windows: Setup still says "ffmpeg with VP9: Not installed":** make sure you opened the new app.
  In **Setup**, the line under **Checkout** should start with **Runtime PKP1.2.2**. If it shows an
  older version, close the app and open the new one again.
- **The Switch's Updates page still says "PC needed":** the rest of its message now says what is
  missing (game files, the shader pack, or another game version). Do what it says in the desktop
  app, then check again. Nothing is wrong with your install.
- **The Switch update fails, or the game misbehaves after it:** in the PKP2NX app open
  **System → Updates → Undo last update** to go back. If the settings app does not start, open
  **PKP2NX Rescue** from the homebrew menu.
- **Anything else:** please open an issue on GitHub (the **Issues** tab of this project) with your
  `last.log` and `last-summary.txt` (in the game's `logs` folder) and a line on what you did. Every
  report helps, and we read them all.

### Fixed

- **Switch updates after a desktop install: "PC needed. Check the Atmosphere override folder."** A
  game installed with the desktop app has its runtime in the title and no override folder, and the
  Updates page required that folder. It now accepts a missing folder and makes it when it installs
  an update. A game whose files sit beside an update (`updates/<version>`) is accepted too; the
  game version is still checked.
- **Clearer "PC needed" messages on the Updates page:** each says what is missing.

### Improved

- **Windows: ffmpeg comes with the app.** The Windows download brings an unmodified ffmpeg (LGPL)
  for the movie step and uses it before any other. Its license and the source of every library in it
  are in the app's license folder.

- **A new movie guide** (`docs/movies.md`): getting ffmpeg and making the
  movie pack, click by click, for Windows, Linux and Mac.

- **PKP2NX Rescue with nothing to undo:** after an install made with the
  desktop app, Rescue said "Wrong or incomplete recovery kit. Use the PC
  backup." It now says there is nothing to undo, because Rescue only puts back
  files after an update installed on the console itself.

## PKP1.2.1.1

You must own the game and supply your own dump. No game data is included.

**A small hotfix for PKP1.2.1.** It fixes two things in the desktop app, both reported by a player on
Reddit (thank you):

- If your game has DLC, the app kept saying "Game data: Changed since the copy" and sent all the game
  data to your Switch again every time you copied.
- On Windows, copying over USB could end with "Windows MTP rename requires the source and destination
  in one folder" when an old Ounce2NX settings app was still on the SD card.

Nothing else changed: the game and the Switch side work exactly as in PKP1.2.1. Its notes still
apply, including that its fixes need more testing on a Switch.

### Do I need it?

- **Your game has DLC, or you copy over USB on Windows:** yes, please update.
- **Neither:** you can skip it. Updating does no harm either.

### How to update

1. Download the desktop app for your computer from the list below, or from
   [pkp2nx.com/install](https://pkp2nx.com/install).
   - **Windows:** unzip `PKP2NX-windows-x86_64.zip` to a short folder such as `C:\PKP2NX-1.2.1.1`
     and run `bin\pkp2nx-gui.exe`.
   - **Linux:** use the new `PKP2NX-x86_64.AppImage` in place of your old one.
   - **Mac:** use the new `PKP2NX.app` from `PKP2NX-macos-arm64.zip` in place of your old one.
2. Open it. Your keys, console connection and games come along by themselves.
3. Go to **Games → Pokopia**. **Game data** should now say **Copied**. There is no need to copy the
   game again.
4. **On the Switch (optional):** open the PKP2NX app, **System → Updates**, and install PKP1.2.1.1. It
   only changes the version number there, so skipping it is fine.

### If something goes wrong

- **The USB copy stopped with the "Windows MTP rename" error before:** just copy again with the new app;
  it finishes the step that failed. Your game files from the earlier copy are fine.
- **Game data still says "Changed since the copy":** make sure you opened the new app, not an
  older copy you still have. If it is the new one, copy once more; after that the warning should stay
  away.
- **The Switch update fails, or the game misbehaves after it:** in the PKP2NX app open
  **System → Updates → Undo last update** to go back to PKP1.2.1. If the settings app does not start,
  open **PKP2NX Rescue** from the homebrew menu.
- **Anything else:** please open an issue on GitHub (the **Issues** tab of this project) with your
  `last.log` and `last-summary.txt` (in the game's `logs` folder) and a line on what you did. Every
  report helps, and we read them all.

### Fixed

- **Desktop app: "Game data: Changed since the copy" stayed after every copy when the game has DLC.**
  The app never counted the game data as copied, so it kept the warning and sent all the game data
  again with each copy. It now sees the copy as done; a record from an earlier copy counts too, so the
  warning goes away without copying again. The game itself was not affected.
- **Desktop app on Windows, copying over USB: "Windows MTP rename requires the source and destination in
  one folder".** After a copy, the app moves an old `Ounce2NX.nro` settings app into a backup folder;
  over USB on Windows that move failed and the copy ended with this error. It now copies the old app
  across, checks it, and removes the original.

## PKP1.2.1

You must own the game and supply your own dump. No game data is included.

**This release needs more testing.** Its fixes were tested on a PC but not yet on a Switch. If a problem
listed below still happens for you, please report it again on GitHub with your new `last.log` and
`last-summary.txt` (in the game's `logs` folder) and a short note of what you did. If PKP1.2.1 makes
something worse, go back to PKP1.2: in the PKP2NX settings app open **System → Updates** and choose
**Undo last update** (available until you press **Keep this update**), or install PKP1.2 from its
release page with the desktop app.

### Fixed

- **Settings menu: a switch in a tab's second row could show the wrong value.** The game draws its own
  handy bag setting in that row, so the Cheats tab's **Item editor** switch could stay on "Off" while it was
  on (GitHub issue #1). Our tabs no longer use the two rows the game keeps for its own options, so every
  switch shows what it is set to. A tab now holds up to 11 rows before it pages; the Time tab shows two
  events a page.
- **Frame generation (experimental): less stutter.** With frame generation on, each game frame waited
  about 27 ms for the graphics chip before PKP2NX could add its in-between frame, so the game fell to about
  26 frames per second and the extra frames came out uneven. The queue that carries that work now holds
  several frames, so the wait should be gone. Not yet tested on a Switch; frame generation stays off by
  default.

### New

- **A clear message when the game files on the SD card are incomplete.** When a copy of the game data
  stopped part way, the game used to show a black screen and go back to the Home menu (GitHub issue #2).
  The desktop app now records how many game files it is about to copy and their size, and the Switch checks
  them at start: if any are missing, it says how many and asks you to run **Copy to the console** again.
  Game files copied by hand are not checked.

## PKP1.2

You must own the game and supply your own dump. No game data is included.

**Coming from PKP1.1:** install this version with the desktop app, as before
(the PKP1.1 settings app cannot update itself). From PKP1.2 on, the Switch
settings app installs later updates itself (System → Updates). **Coming from a
PKP1.2 test build:** the Updates page offers it.

### New

- **In-app updates on the Switch.** System → Updates checks, downloads and installs signed updates without
  the PC. It keeps a copy of the files it replaces, so **Undo last update** and the PKP2NX Rescue app can
  go back. **Keep this update** ends that once you are happy. An update that needs new shader packs is
  not offered on the Switch: install it with the desktop app. **Test builds on / off** (off by default)
  offers early test versions to testers.
- **The desktop app tells you about a new version** (Settings → Updates): it checks only when you ask,
  says when a newer release (or, with Test builds on, a test build) is out, and opens its page.
- **PokoHexNX save editor (experimental),** in its own **Save editor** tab of the Switch settings app,
  ported from PokoHex by berichan (GPL-3.0). It opens a JKSV backup from `sdmc:/JKSV/Pokopia` and saves
  your changes as a **new** backup next to it; your game save and the chosen backup are never changed.
  Restore the new backup with JKSV to play with it, and keep the original until you have checked the
  game. For game version 3.0.0 it edits the player name, Life Coins, the bag, moves and reactions, and
  villagers (friendship and name talks), and unlocks the Pokedex, habitats, recipes and cooking lists.
  Photo ops and the map are not available yet. Item and Pokedex names are built on the console from
  your own game files the first time you open it. Each backup is checked when it is opened, and any
  part of the save that does not look as expected is switched off for that save. It writes
  `pokohexnx.log` (save version, check results as numbers, which fields changed; no names or values),
  sent only if you use Send Logs.
- **Time travel in your own time zone, and a simpler Time tab.** The Mods menu's Time tab starts with
  **Back to real time**, then a **Game clock** line that says what happens when you close Settings,
  then the events: move an event to **Travel here** and the game goes to 12:00 on its first day. A new
  **Time zone** row (UTC-12 to UTC+14; `time_zone` in `mods.ini`, half hours there too) makes dates,
  times and events use your local time. If you close the pause menu before the trip, it waits until you
  next open the pause menu instead of being dropped.
- **Cheats tab.** The cheats and the item editor have their own tab. **Add coins** is a slider (+100 up
  to +500,000, or up to the limit), and the Water Gun area cheat is a slider too (the game's own, then
  25 to 100 cells); both apply when you leave Settings.
- **The game starts in the console's language** (on by default; "Console language" in the game's
  settings, or `system_language = off`), and the HOME menu shows the title's name in every console
  language for titles built with this version. From upstream Ounce2NX 0.1.6. Not yet tested on a
  console.
- **1% and 0.1% lows** in the log and `last-summary.txt`, for performance reports.
- **Save Inspector:** Life Coins in 3.0.0 saves are now shown as checked (the place was confirmed on a
  real save).
- **Guides:** `docs/testing.md` (short tests anyone can repeat and what to send) and `docs/modding.md`
  (for mod makers).

### Changed

- **The folder is now `/switch/pkp2nx`.** Older setups keep `/switch/ounce2nx` until PKP2NX renames it
  by itself, with every file in it: the next time the game starts after an update is kept. After the
  rename, older versions can no longer be installed from the Updates page. Details: `docs/usage.md`,
  "The folder's old name".
- **One settings app.** The outdated second copy `Ounce2NX.nro` from before the PKP2NX rename is put
  aside when updating; only `PKP2NX.nro` remains in the Homebrew Menu.
- **Clearer Mods menu.** Every row says what moving it does: action rows read **Not used | Use now**
  and show **Done** or **No change** after use. Jump momentum and Camera aim are one slider each (the
  far left is Off); your `mods.ini` values are kept. Turning on Cheats or Box tabs shows their rows at
  once, the cursor stays where it was, and rows that never showed on screen now do.
- **Less GPU work with no log.** The frame timing measurements now run only while a log is being
  written (Log detail Normal or more), so players with the log off no longer pay for them.
- **Windows first.** The Windows app is now the main way to use PKP2NX on Windows; the Linux app under
  WSL2 is the fallback. The release page lists which file is for whom.

### Fixed

- The second and third rows of the Mods, Cheats and Time tabs showed the game's own texts about the
  handy bag and graphics quality; they show their own descriptions now.
- Updates: after PKP2NX Rescue put the previous version back, the Updates page refused to update
  until the PC cleared it. It now shows "Previous installation restored." and can update again.
- Updates: **Cancel download**, **Undo last update** and **Keep this update** are grayed out when
  there is nothing to cancel, undo or keep.

### Known limits

- The save editor has not yet been tested by restoring an edited backup on a console. Make a backup
  with JKSV before you restore an edited one.
- The cooking list's place in 3.0.0 saves has not yet been seen on a save with cooked dishes.

## PKP1.2-pre3

A test build for the developer's own update tests. You do not need it: stay on
PKP1.1 (or PKP1.2-pre2) and wait for PKP1.2, which follows shortly with the same
changes. You must own the game and supply your own dump. No game data is
included. Consoles on PKP1.2-pre2 with Test builds on get it in the Switch
settings app (System → Updates).

- **1% and 0.1% lows in the log.** The frame pacing summaries and `last-summary.txt` now include the
  frame rate of the slowest 1% and 0.1% of frames, for performance tests.
- **One settings app.** Consoles set up before the PKP2NX rename had a second, outdated copy called
  `Ounce2NX.nro` in the Homebrew Menu. Updating now puts it aside in `updates/retired/` (Undo and
  PKP2NX Rescue bring it back). Only `PKP2NX.nro` remains.
- **The folder is now `/switch/pkp2nx`.** Older setups keep `/switch/ounce2nx` until PKP2NX renames it
  by itself, with every file in it. The rename happens the next time the game starts, once the update
  can no longer be undone (new **Keep this update** button on the Updates page). Your old recovery
  files are kept. After the rename, older versions can no longer be installed from the Updates page.
  Details: `docs/usage.md`, "The folder's old name".
- **A simpler Time tab.** The Mods menu's Time tab now starts with **Back to real time** (one press
  puts the game back on the console's clock whenever the time was changed), then a **Game clock** line
  that says what will happen when you close Settings, then the events. Press left or right on an event
  to pick it: the row says **Picked** and the Game clock line shows the date, for example "Travel to
  26 Dec 2026, 12:00". Events land at 12:00 on their first day, well inside the event (events run from
  05:00 on the first day to 04:59 on the last); the event running now says **Now**. Close Settings and
  stay on the pause menu: the game saves and goes back to the title in the picked time. If you close
  the pause menu first, the trip waits (the Game clock line says **Waiting**) and happens the next time
  you open the pause menu; the game keeps its clock until then. Before, the trip was quietly dropped
  after 30 seconds. The custom date and time rows are at the bottom.
- **Time travel in your own time zone.** The Time tab has a new **Time zone** row (UTC-12 to UTC+14,
  in whole hours). Set it to your console's time zone and the date, the time and the events use your
  local time. It is saved in `mods.ini` as `time_zone` (hours from UTC, for example `time_zone = 7`;
  for a half-hour zone write it there, for example `time_zone = 5.5`). Changing only the time zone does
  not move the game's clock. UTC stays the default.
- **Clearer Mods menu.** The game's menu rows only react to left and right, so every action row now
  reads **Use now** and every description starts with what moving the row does and when it
  takes effect. Cheat actions show **Done** or **No change** after you use them. Turning on Cheats
  or Box tabs shows their extra rows at once (before, only after leaving Settings). Moving a row keeps the cursor where it was instead of jumping back to the top. One row
  in each of the Mods, Items and Time tabs never showed on screen; every row shows now.
  Turning Cheats (or Box tabs) on or off keeps the cursor on that switch
  (before, a new Page row could push it onto the row above), and the four cheat rows now start with
  "Cheat:" and say what they do. **Add coins** is now a slider: choose None, +100 up to +500,000, or
  Up to the limit, and the coins are added once when you leave Settings (before, a flat 1,000 per move).
- **Sliders instead of a switch plus a row.** Jump momentum is one slider (Off, 25 % to 100 %) and
  Camera aim is one slider (Off, the game's own reach, then 1 to 4 extra cells); the separate
  strength and reach rows are gone. Your `mods.ini` values are kept. The Water Gun area cheat is a
  slider too (the game's own, then 25 to 100 cells), set when you leave Settings.
- **Action rows say what they do.** Cheat actions read **Not used | Use now**, Back to real time reads
  **Traveled | Use now**, and each event reads its dates (or Now, Picked) | **Travel here**, instead
  of the same word twice. Read-only rows show their value once.
- **Descriptions on the second and third rows.** On the Mods, Cheats and Time tabs, the second and
  third rows showed the game's own texts about the handy bag and graphics quality. They now show
  their own descriptions.
- **Cheats tab.** The cheats and the item editor moved out of the Mods tab into a Cheats tab of their own,
  in place of the Items tab. Turning on Cheats shows the four cheats under it; turning on Item editor
  shows the Item and New count rows under it.
- **Save editor with no backups.** When there was no JKSV backup to list, a stray selection frame
  floated in the middle of the screen. The page now has a **Check again** button to list the backups
  again after making one with JKSV, and no stray frame.
- **Testing guide.** `docs/testing.md` lists short tests anyone can repeat (install, updates, Rescue,
  time travel, Mods menu, save editor, performance, Link Play, crashes) and what to send with a report.
- **Updates after PKP2NX Rescue.** After Rescue put the previous version back, the Updates page
  refused to update until the PC cleared it. It now sees the restore, shows "Previous installation
  restored." and can update again.

## PKP1.2-pre2

A pre-release for testing. You must own the game and supply your own dump. No
game data is included. Install this version by hand (the settings app of 1.1
cannot update itself). From this version on, the Switch settings app installs
later updates itself: System → Updates, with Test builds on for test builds.

### New in this test build

- **In-app updates without the PC.** Before, the Switch settings app could only install an update on a
  console the PC had prepared for that exact release; every other console got "Use the PC". Now the
  console prepares itself: it keeps a copy of the files it replaces (for Undo and the Rescue app) and can
  update again later.
- **Test builds (opt-in):** "Test builds on / off" in System → Updates on the Switch, and Settings →
  Updates in the desktop app (which only tells you about a newer version and opens its page). Off by
  default; nothing changes for anyone who leaves it off.
- An update that needs new shader packs is not offered on the Switch: install it with the desktop
  app, which rebuilds the shader packs.
- The save editor has its own **Save editor** tab in the Switch settings app
  (it was a section at the bottom of the game's tab).
- The Save Inspector shows Life Coins for 3.0.0 saves as checked.

### New (experimental, first in PKP1.2-pre1)

- **PokoHexNX save editor** in the Switch settings app, in its own **Save
  editor** tab next to the game, ported from PokoHex by berichan (GPL-3.0). It opens a
  JKSV backup from `sdmc:/JKSV/Pokopia` and saves your changes as a **new**
  backup next to it. Your game save and the chosen backup are never changed.
  Restore the new backup with JKSV to play with it, and keep the original until
  you have checked the game.
- For game version 3.0.0 it edits the player name, Life Coins, the bag, and
  moves and reactions, villagers (friendship and name talks), and unlocks the
  Pokedex, habitats, recipes and cooking lists. Photo ops and the map are not
  available yet.
- Item and Pokedex names are built on the console from your own game files the
  first time you open the editor.
- **Safety checks:** each backup is checked when it is opened. Any part of the
  save that does not look as expected is switched off for that save.
- **Check log:** while you use the editor it writes `pokohexnx.log` with the
  save version, the check results as numbers and which fields were changed (no
  names or values). It is sent only if you use Send Logs, and sending it helps
  confirm the editor on more saves.

- **The game starts in the console's language** (on by default; turn it off
  with "Console language" in the game's settings, or `system_language = off`).
  A console set to Korean or Chinese no longer starts the game in English. It
  comes with the console files, with no title rebuild. The game has no
  Portuguese text, so Portuguese consoles still get the game's own fallback.
  Idea from upstream Ounce2NX 0.1.6. Not yet tested on a console.
- **Every console language in the title** (on by default; profile line
  `all_languages = off` turns it off): the HOME menu shows the title's name in
  every language. Only for titles built with this version. From upstream
  Ounce2NX 0.1.6. Not yet tested on a console.
- **A guide for mod makers:** `docs/modding.md` covers the rules, which kinds
  of mod need no rebuild, and how to write a code mod.

### Known limits

- Not yet tested by restoring an edited backup on a console. Make a backup with
  JKSV before you restore an edited one.
- The cooking list's place in 3.0.0 saves is worked out from the save's layout
  and has not yet been seen on a save with cooked dishes.

## PKP1.2-pre1

Tagged but not released (the Mac build failed); everything in it is in
PKP1.2-pre2.

## PKP1.1

You must own the game and supply your own dump. No game data is included.

### New options

- **Experimental LSFG frame generation** is off by default. It can add
  intermediate images at the 30 fps limit and may cause input lag, visual
  glitches or instability. It requires your own licensed copy of Lossless
  Scaling. See [setup instructions](../../blob/main/docs/settings.md#experimental-frame-generation-lsfg).
- **Switch settings** use the system language where available. Update-enabled
  builds include manual update checks, download progress and Undo. Keep the
  separate Rescue app available for offline recovery.
- **Send Logs** lets configured Switch and desktop users confirm a private
  text log upload and receive a report ID. Logs can include addresses and
  serial numbers. No upload destination is provided by default.
- **Skip building time (Y-Y)** is now off by default in the in-game Mods
  tab. This shortcut is buggy and can cause crashes.
- **Game size:** each game's page in Settings shows how much space its files
  take on the SD card, and the desktop app shows the size after copying. The
  HOME menu still shows only the small launcher title.
- **Save Inspector (experimental, read-only):** a game's page in Settings
  reads the newest JKSV backup in `sdmc:/JKSV/Pokopia` and shows its game
  version and Life Coins (marked unverified on game 3.0.0). It never changes
  or sends a save.

### Fixed

- **Skip building time on Pokopia 3.0.0** could crash the game when used.
- **Movie re-encoding with FFmpeg older than 5.1:** it stopped with
  "Unrecognized option 'fps_mode'" (for example Ubuntu 22.04's FFmpeg 4.4).
  The movie tool now asks FFmpeg which name it knows and uses `-vsync` on
  older builds.

### Changed

- **Shader pack progress:** until the time left can be estimated, the compile
  part says the largest shaders come first, so a slow start is expected.
- **FAQ:** why the compile starts slow, and how to limit threads and memory
  when a build crashes the PC or WSL.

### Added

- **Bug reports:** a form on the project's Issues page.

## PKP1.0.1

Fixes the settings app crash on switching tabs, adds a guide and a tool to
move your Pokopia save to a Switch 1, and publishes measured performance. As
before, you must own the game and build your title from your own dump and
keys; this release contains no game data.

### New

- **Move your save to a Switch 1 (and back):** [docs/save-transfer.md](../../blob/main/docs/save-transfer.md)
  walks you through moving a Pokopia save from an emulator (Eden, Citron,
  Sudachi, suyu, yuzu, Ryujinx), a PC build or another console to a Switch 1
  with JKSV, and back. `scripts/pkp-save.py` finds emulator saves and builds
  the zip JKSV restores, with your own console's header (a header from
  another console loads as an empty save). Confirmed: a PC save restored on a
  Switch Lite with its progress. Not yet tried on a console: a save from Eden
  or Ryujinx.
- **Performance data:** measured frame rates, frame times and GPU load from 55
  handheld sessions on a Switch V1 and a Switch Lite, with the settings and
  overclock used, in the README and [docs/performance.md](../../blob/main/docs/performance.md).
  `scripts/perf-summary.py` and `scripts/perf-charts.py` make the same tables
  and charts from your own logs.
- **Experimental switches (off by default):** an **Experimental** section in
  the settings app with two switches. Both ran on a Switch Lite for a play
  session without a crash or visible problem; no speed gain has been measured
  yet, so leave them off unless you want to help test. Turn one off if loading
  breaks.
  - **Read ahead** serves small file reads of the game from a 256 KiB window
    while loading (from P4rfa1t/Ounce2NX, MIT).
  - **Prepare small GPU pools early** maps small GPU memory pools ahead of
    time (from P4rfa1t/Ounce2NX, MIT).
- **Settings guide:** [docs/settings.md](../../blob/main/docs/settings.md) says what
  each setting does and does not do, and lists recommended clocks (the setup
  behind the performance data; not compared with others).

### Fixed

- **Settings app crash on switching tabs:** switching tabs (L/R or touch) could
  crash the settings app, most often onto a tab with no buttons such as About.
  Checked on a Switch: the tabs now switch freely.

### Changed

- **Settings app:** rows are regrouped (Graphics, Memory and CPU, Game options,
  Events, Extras, Experimental, Troubleshooting); each note says what a setting
  does and does not do; the System tab has a Recommended clocks card.
- **README:** firmware notes for Link Play and Cloud Islands between 20.5.0
  and 22.5.0.

## PKP1.0

First PKP2NX release, based on Ounce2NX 0.1.5. Pokopia only. You must own
the game and build your title from your own dump and keys; this release
contains no game data.

### New

- **Pokopia 3.0.0 multi-version & DLC support:** runs Pokopia `3.0.0` (with
  `2.0.1a` still supported), `.nup` extraction tools, and add-on DLC (`aoc/`).
- **Switch 1 Link Play:** local co-op between Switch 1 consoles through
  `ldn_mitm` over home Wi-Fi, plus a toggleable Link Play option to build and
  interact everywhere (not only in Palette Town).
- **Self-hosted LAN Cloud Islands:** connects to your own `pkp2nx-cloud-server`
  on your home network (`cloud_host` / `cloud_time_port` and `cloud_ca.der`),
  using the console's own account and real LAN address while official Nintendo
  servers stay blocked.
- **Dated in-game events & Time controls:** Switch 2 clock/event hooks
  (`Online events` / `clock_date`) plus an in-game **Time** settings tab for
  island time adjustments.
- **Mod-hook framework & built-in Pokopia mods** (all toggleable in-game in the
  Settings menu and saved to `mods.ini`):
  - **In-game Settings tabs:** dedicated **Mods**, **Items**, and **Time**
    tabs added inside Pokopia's own Settings screen.
  - **Gameplay QOL:** Jump momentum (adjustable strength), Camera aim reach,
    Bag sort and auto-sort, Box tabs (multiple pages, big box tabs, carry/move/
    sort/storage helpers), Craft recipe search filter, Save anywhere (`Y Save`
    prompt), Unlimited crafting storage range (`cycalo`), Skip building wait
    time (`Y` twice on the remaining-time screen), Title Continue fixes, and
    hiding the "connection unstable" banner during LAN Link Play.
  - **Item Editor & Cheats:** built-in toggleable item spawner/editor and
    Simple Cheats (`Doker`, e.g., water gun, coins, PP, and bag cheats).
- **Native Windows x64 build (`PKP2NX-windows-x86_64.zip` and
  `pkp2nx-toolkit-windows-x86_64.zip`):** ported from `P4rfa1t/Ounce2NX` (MIT),
  including native Windows USB (MTP) support (`o2n-mtp.exe`), **experimental**. WSL2 remains the dependable
  Windows route.
- **Documentation:** beginner Setup Guide with the verified Switch 1 /
  Atmosphère / Hekate / Horizon OC / `ldn_mitm` checklist, Cloud Islands
  guide, FAQ updates, and Known limits.

### Changed

- **Complete PKP2NX UI, UX & icon overhaul:**
  - Replaced upstream box branding with original PKP2NX dual-chevron icons
    (`o2n_icon.png`, `icon.jpg`).
  - Redesigned the Switch homebrew app (`PKP2NX.nro`) into a custom
    top-tabbed shell (`PkpShell`) with `L`/`R` pills and touch-tap tab
    switching.
  - Redesigned the desktop app (`pkp2nx-gui` / `pkp2nx-gui.exe`) into a
    minimal top-bar layout.
- **Release & binary naming:** renamed all release downloads
  (`PKP2NX-x86_64.AppImage`, `pkp2nx-toolkit-linux-x86_64.zip`,
  `PKP2NX-windows-x86_64.zip`, `pkp2nx-toolkit-windows-x86_64.zip`) and
  internal binaries (`pkp2nx-game.nso`, `PKP2NX.nro`, `pkp2nx-gui`), while
  keeping `/switch/ounce2nx/` on the SD card so existing setups keep working.
- **Pokopia-only focus:** removed non-Pokopia game profiles so all runtime,
  tool, and doc updates stay focused on Pokopia.
- **Runtime reliability & diagnostics:** switched mod timing to `cntpct_el0`
  (avoiding Horizon's `cntvct_el0` EL0 trap), moved island-time HTTP calls onto
  non-blocking game sockets (`pkp_http`), hardened mod-hook/lazy-memory
  handling, and added standalone host tests (`net_http`, `win_mtp`).
- **License & attribution:** adopted `GPL-3.0-or-later` (`LICENSE`) while
  preserving Ounce2NX's MIT notice (`LICENSE.Ounce2NX`) and bundling all
  mod and Windows third-party notices.

## Before PKP2NX

PKP2NX began as Ounce2NX 0.1.5 by traumzip. What changed up to that version, for
Pokopia and for the other games that Ounce2NX runs, is in the
[change list of Ounce2NX](https://github.com/traumzip/Ounce2NX/blob/main/CHANGELOG.md).
