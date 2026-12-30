# PKP2NX Settings: What Each One Does and Does Not Do

Open the **PKP2NX** app on the Switch and choose a tile. Changes are saved at
once and apply the **next time the game starts**: close the game from the HOME
menu first. Each row also shows a short note under it. Everything here is per
game, in `settings.ini` in the game's folder ([usage guide](usage.md) lists the
file keys).

| Tile | What is there |
|---|---|
| **Graphics Settings** | How the game should run: **Prioritize Performance**, **Prioritize Graphics**, or **Custom**, which opens **Graphics** and **More Picture and Speed**. |
| **Saves** | Back up, restore and edit your save |
| **Extras** | **Events**, **Extras**, **Memory and CPU**, **Experimental** |
| **Something Wrong?** | The last run, logs, the HOME menu icons, repair of the title, recommended clocks; and on a page of their own **Reset**, **Troubleshooting**, **Details**, **Remove** |
| **App Settings** | Colors, updates, about |

The pictures below come from the app running on a computer, not from a console.

![The first page](img/switch-home.png)

![Graphics settings](img/switch-picture.png)

## Graphics Settings: Graphics

| Setting | Does | Does not |
|---|---|---|
| 3D Resolution | Sets how many pixels the 3D world is drawn with, 1280x720 at most. Lower is faster and blurrier. **The biggest effect on speed.** | Blur the text: menus are always drawn in full. |
| Upscaling | Chooses how a smaller picture is brought up to 1280x720. **SGSR 1** has the sharpest edges, **Bilinear + Sharpening** (the default) and **Catmull-Rom** are a little clearer than the game's own way. FSR 1 and Bilinear leave the picture soft and are the fastest: they looked the same where we tested. | Do anything at 1280x720, or raise the speed: it makes a lower 3D Resolution look better. |
| FPS Limit | Sets the most frames a second the game shows (default 30). | Make a slow scene faster: it is a limit, not a boost. |
| Dynamic Resolution | Draws smaller in busy places and at full size again after, to stay near the FPS limit. | Go below **Lowest Resolution**. |
| Lowest Resolution | Sets how far dynamic resolution may go down. | Do anything while dynamic resolution is off. |
| Largest Texture Size | Cuts larger textures to this size. | Change much in Pokopia: use **Texture Detail** there. |

Rows that do nothing under your current choices show their note in orange.

## Graphics Settings: More Picture and Speed (Pokopia)

| Setting | Does | Does not |
|---|---|---|
| Shadows | Off, Low, Medium or High (the game's). Any shadows cost speed in busy places. | Remove the shadows of clouds. |
| Shadow Distance | Sets how far away things still have a shadow. Nearer also makes them sharper. | Do anything while Shadows is Off. |
| Ambient Occlusion | Darkens corners and creases a little. | Cost much speed. |
| Texture Detail | Sets how sharp surfaces are. Higher takes more memory. *Full* is as sharp as memory allows and gets blurrier when it runs low. | Speed up the game when lowered: it saves memory. |
| Shorter Pause When Saving | The game stands still for less time while it saves. | Change the save itself. |
| Sound Effects Code | *Faster* does the same work with less load on the processor. | Change the sound. |

### What They Cost, Measured

One start for each setting, in the same busy town: a Switch Lite at 1020 MHz
(CPU), 460.8 MHz (GPU) and 1600 MHz (memory), no FPS limit, 960x540. *Graphics
time* is the work of the graphics chip for one picture: less is better.

| What was changed | Frames a second | Slowest 1% | Graphics time |
|---|---|---|---|
| Nothing (four starts) | 26.5 to 28.5 | 21.5 to 24.0 | 27 to 29 ms |
| 3D resolution 1280x720 | 25.1 | 21.7 | 39 ms |
| 3D resolution 704x396 | 27.3 | 22.2 | 22 ms |
| Upscaling FSR 1 | 29.1 | 23.8 | 27 ms |
| Upscaling Bilinear | 28.3 | 23.3 | 27 ms |
| Shadows Low | 25.9 | 21.3 | 30 ms |
| Shadows High | 26.3 | 21.1 | 32 ms |
| Shadows High, the game's distance | 26.2 | 22.0 | 31 ms |
| Ambient occlusion on | 28.6 | 24.0 | 28 ms |
| Texture Detail 512 | 25.8 | 19.6 | 29 ms |
| Texture Detail Full | 28.2 | 22.4 | 27 ms |
| RAM compression off | 26.7 | 21.9 | 29 ms |
| 4th CPU core off | 28.1 | 23.1 | 27 ms |

<a id="upscaling"></a>**Upscaling, measured on a Switch V2** (CPU 1224 MHz, GPU 768 MHz, memory
1600 MHz), one start each, at the same spot. *This step* is only the part that
enlarges the picture:

| What was chosen | This step | Graphics time |
|---|---|---|
| 1280x720, nothing to enlarge | none | 42.8 ms |
| 960x540 with SGSR 1 | 1.7 ms | 31.1 ms |
| 960x540 with Bilinear + Sharpening | 1.5 ms | 31.5 ms |
| 960x540 with Catmull-Rom | 1.2 ms | 30.4 ms |
| 960x540, the game's own way | 0.4 ms | 28.8 ms |

The same settings differed by up to 2 frames a second from start to start, so a
smaller difference than that says nothing. At these clocks the processor is the
limit in this town, which is why a smaller picture gains so little here. At the
console's normal clocks the size counts for more: 16.2 frames a second at
1280x720, 23.8 at 960x540 and 24.8 at 704x396, on the same Switch Lite.

![Lighter Shaders, texture detail and shadows](img/switch-more.png)

### Lighter Shaders

Under **Graphics Settings**, at the end of **Graphics**. On for new players from PKP1.5. If you
played before, updating leaves it as you had it. A shader is a
small program that tells the graphics chip how to draw something. With this on, seven of the game's own shaders are replaced by
edited copies that leave out work you cannot see:

| Edited shader | What it leaves out |
|---|---|
| Fog | The waves at the edge of a fog layer, where that layer cannot reach. |
| Menus and signs | Color corrections that are set to change nothing. |
| Shadows, only with Shadows Off | Sixteen looks for a shadow at each point, when no shadow is drawn. |
| Lighting, three shaders (new in PKP1.5) | Angles that are worked out and turned back at once, and values kept waiting while the lamps are added up. |
| Final picture (new in PKP1.5) | Seven effects, such as grain and lens glare, while the game has all of them off. |

**Why:** the graphics chip has less to do, and the picture is meant to stay the same.
On our Switch Lite with Shadows Off (CPU 1224 MHz, GPU 845 MHz, 960x540), a
frame took about 24.3 ms of graphics time instead of 26.6. On a Switch V1 with
Shadows Low, we measured no gain. Those numbers are for the first three. The four
new ones took about another 4 ms off a frame on a Switch V2 at 1280x720. All seven
together took about 7 ms off there ([numbers](performance.md#lighter-shaders)).

**What you need:** a shader pack that has the edited shaders. A pack built with
PKP1.5 has all of them, one from PKP1.4 has the first three. What a pack lacks
stays as the game made it, and the game runs as before. To add them to a pack you
already have:

1. In the desktop app, open **See Every Step → Shader Pack** and select **Build Again**.
   If your pack is otherwise up to date, the app builds only the shaders it lacks and
   puts them into a small file next to it, `shaders.fix.pack`. That takes minutes, also
   when the work files are gone.
2. Go back to the first page and select **Copy and Install**.

The edited copies are made on your computer from your own game. PKP2NX ships
only the short list of changes.

## Extras: Memory and CPU

![Memory and CPU settings](img/switch-cpu.png)

| Setting | Does | Does not |
|---|---|---|
| RAM Compression | When memory runs short, packs away memory the game is not using, with short pauses. | Add memory, or change anything while memory is not short. |
| 4th CPU Core | Lets part of the work run on the console's 4th core, which a Switch 1 game normally cannot use. *PKP2NX Only*: our graphics work. *Shared with the Game*: also the game's background work, for more frames where the processor is the limit. *If the Game Asks*: also threads of the game that ask for it. | Change clock speeds. |

## Extras: Events and Extras

- **Online Events** tells the game that it is online and its clock is right, so
  events with a date open. It does not send anything over the network
  unless you set up a self-hosted Cloud server ([guide](cloud-islands.md)).
- **Event** starts the game's clock on the day of an event, each time the game
  starts. The console's own clock stays as it is.
- **Status Overlay** shows frames a second and memory in a strip on the screen.
- **Video Recording** lets you hold Capture to save the last seconds of play. It
  sets 96 MB of memory aside, so leave it off if memory is short.
- **Console Language** starts the game in your console's language, if it has it.
- **Loading Screen** shows a picture while the game starts, in place of its
  black screen. *Ditto*, the default, is the game's own loading screen: your
  Switch saves it from the game's screen the first time you load a world, and
  shows it from the next start on. Until then you see *Light*. *Light* and
  *Dark* are pictures by PKP2NX.
  The saved file, `loading-ditto.bin` in the game's folder, stays on your card;
  delete it to have it saved again. *Off* leaves the game's own black screen. It
  does not make the start shorter. The desktop app has the same choice under
  **Settings**, **Open Setup**.
- **Vanilla Mode** plays the game as it came: no mods, no cheats, and none of our tabs
  or buttons in it. Off by default. Graphics settings, frame generation, and the
  save editor stay in the apps, and each is still your choice there. Your mods keep
  their settings for when you turn it off. Our repairs stay on: the fixes for bugs of
  game 3.0.0 itself, no "connection is unstable" banner, and the aim of a USB mouse.
  In Link Play, visitors can only look around in story towns, as the game has it. With the mode
  off, they can build there, even though the game still announces Spectator Mode. A Cheaters
  Chest is an ordinary box in this mode, and its own items wait in your save. Take out what
  you put in here before you use it as a chest again. The desktop app has the same choice
  under **Settings**, **Open Setup**. Version 2.0.1a never has mods, so it plays this way
  already.
- **Mods and Cheats Tabs** shows or hides the *Mods*, *Cheats*, and *Testing* tabs
  in the game's own Settings. On by default. Mods that are on stay on when the
  tabs are hidden. The desktop app has the same choice under **Settings**, **Open
  Setup**. Pokopia 3.0.0 only: 2.0.1a has no such tabs.

### In the Game's Testing Tab

For Pokopia 3.0.0. All off by default, and off in Link Play. In the game, open **Settings**, go to the
**Testing** tab, and turn on **Testing Features** first.

- **Free Crafting** (cheat): crafting needs no materials and takes none.
- **Gathering Boost** (cheat): breaking and picking natural things gives 2, 3, or 5 times as much. Things
  you placed, and berries shaken from a tree, come in the normal amount.
- **Cheaters Chest** (cheat): a chest with 120 slots of its own, the same in every town. The game's shop has
  it from the next start of the game on, or once you turn it on. Turned off, it is an ordinary box, and its own items wait in your save.
- **Longer Food Power-Ups** (cheat): a move powered up by a meal stays powered up for 2, 3, or 5 times as many
  uses. Turn it off, and what you have left still counts down to zero.
- **Free Building** (cheat): a building needs no materials and one helper, the builder. Kits that ask
  for a certain helper keep all of theirs. Items you already put in a kit are used up as always.
- **Undo Last Block:** **Use now** takes back the last block you placed or broke, up to ten, one at a time.
  The item goes to your bag or comes from it. It says why when a step cannot be undone. Blocks only, no furniture.
- **Bigger Stacks** (cheat): one slot holds up to 255 of an item, in the bag and in boxes. When you turn it
  off, stacks above 99 are split into free slots of the same bag or box. One with no free slot stays whole and
  safe in PKP2NX, and the limit stays at 255 until it is split or used up. That is also so for a stack in a
  Cheaters Chest or on pages 5 to 7 of a Bigger Portal Pod: put it in your bag, and it is split there. **Before Link Play, or before you play
  this save without PKP2NX,** turn it off, visit each town where you put big stacks in boxes (they are split
  when you arrive), and check that no stack is above 99: the game itself cuts those to 99.
- **Auto-Run:** press the left stick in shortly to keep going forward, and turn with the camera. It stops
  when you move the stick, press it in again, or use another button, except B, R, the right stick, and the
  D-pad. It also stops when a talk, an event, or a loading screen takes over.
- **Play as a Resident:** you look like the resident nearest to you when you turn it on. B, Y, ZL, or ZR
  turns you back, and so does A when there is nobody to talk to. Wait about three seconds, then
  press the button again to use it. The look returns after about nine seconds without those buttons and
  with nothing in your hand. Talks and events turn you back too. To choose another resident, turn it off,
  close Settings, stand near them, and turn it on.
  You can choose up to eight different residents before you travel or restart the game. After a restart, the
  nearest resident is chosen again. Under water, some residents only glide, with stiff arms.
- **Camera Distance** and **Building Camera:** the outdoor camera stays farther away, always or only while
  you hold a block or furniture. More of the town is in view, so the game can run slower.
- **Bigger Portal Pod:** the Portal Pod has 140 slots on seven pages. While it is off, items on pages 5 to 7
  wait in your save. The game without PKP2NX does not show them either, so take them out before you go back.
- **Free Photo Camera:** in photo mode, press L + R. The left stick then moves the camera, L lowers it, and
  R raises it, also in a selfie. It stays inside the town and out of solid things. L + R again, or
  leaving photo mode, puts it back.
- **Go Home When Stuck:** hold L, R, ZL, and ZR for three seconds to load the town you are in again and
  arrive at home. It helps when an event or a screen never ends.
- **Hide Screen Info:** hold the left stick in for a second to hide all on-screen info, and again to show
  it. A menu or a talk brings it back too.
- **Minimap:** shows the pause menu's town map on the left while you are outdoors. It hides with the other
  screen info. Your mark moves with you, but the map picture is new only each time the map opens.
- **Look-At Info:** shows the name of the block, furniture, or resident in the middle of the picture, up to 8
  blocks away. It uses the game's Nearby Habitats box, which shows habitats again when you look at nothing.
- **Pokedex Teleport:** press Minus on a Pokedex entry, then close the menus to stand beside that resident.
- **Resident Finder:** open a resident's Pokedex entry, and it gets a large picture on the pause menu's map.
  The row's text says when it is indoors, not in this town, or in a place the map does not show yet.
- **Legendary Tracker:** the row's text says which legendaries can appear on your next Dream Island trip,
  and with which doll. "Can appear" is a chance, and some also wait for your story progress, which it does
  not check.
- **Item Finder:** pick an item that is in a box in this town, and see which boxes hold it, how many, and how
  many blocks away they are. From the game's next start, it has a tab of its own. It only reads, and lists the
  8 nearest boxes.
- **Resident Battle:** *Use now* starts a friendly match between the two residents nearest to you, within 10
  blocks. Close the menus to watch. The winner is random, and friendship stays as it is.
- **Color Presets:** the world in other colors: Vivid, Warm, Cool, or Black and White. Menus and text keep
  theirs.
- **Colorblind Assist:** moves colors apart that look alike when you see red, green, or blue less well.
  It works together with a color preset.
- **Achievements:** 20 goals counted from your save. From the game's next start, a tab of its own shows them
  and your play time. Goals wait while a cheat is on. One that a
  one-time cheat reaches, such as Add Coins, does not count.
- **Your Own Music:** plays your own files in place of a town's music, in the order of their names. Put
  them in `/switch/pkp2nx/games/pokopia/music/` on the SD card as 16-bit WAV files of up to 48,000 Hz (about
  10 MB a minute). The game's music volume sets theirs too. Events and music players keep the game's music.
- **Daily Checklist:** today's daily challenges, shop goods, stamp card, Dream Island trip, and event on a tab of
  its own, from the game's next start. It only reads.
- **What's Missing:** names the items, habitats, dishes, and Pokedex entries your save still lacks. From the
  game's next start, it has a tab of its own. DLC entries show only if you have that DLC. It only reads.

## Saves

![The Saves page](img/switch-saves.png)

Back up your save, put a backup back, or edit a copy, without another app. Close the game first.

- **Back Up Now** copies your save to the SD card, into `/switch/pkp2nx/saves/`, and checks the copy.
- **PokoHexNX (Beta)** backs your save up, then opens the save editor. **Extras** has it too.

Press A on a backup for what you can do with it:

- **Restore** replaces your save with that backup. The save you have now is
  always backed up first; it appears in the list as **Before a restore**. If the app is closed or
  the power goes during a restore, your save stays as it was or is the restored one, never a mix.
  Open the Saves page again and it tells you.
- **Edit a Copy of It** opens the save editor: player, bag, villagers, moves, wheels, upgrades,
  catalog, and collection. Items and villagers are listed by name, from your own game files. Press Y
  to undo the last change. It saves your changes as a new backup and asks if you want to use it in
  the game now. Choose **Not Now** to restore it later.
- **Delete** removes that backup from the SD card, after a question. It cannot be brought back. The
  save you play with is not touched.

If more than one player has a save, the app asks which one. A player without a save must start the
game once before you can restore to them. JKSV's backups of the game are listed too.

The app never writes over a backup, and deletes one only when you choose **Delete** and confirm.
The PC app can ask for a backup: this app then opens the Saves page by itself and asks you once.

If a backup needs more room than the save has, the save is made larger on the console and stays that
size.

## Experimental (Off by Default)

Turn these off if loading, the picture or stability gets worse. **Read Ahead** and
**Prepare Graphics Memory Early** come from P4rfa1t/Ounce2NX (MIT); neither has a
measured speed gain.

![Experimental settings](img/switch-exp.png)

| Setting | Does | Does not |
|---|---|---|
| Read Ahead | Serves small game file reads from a 256 KiB buffer while loading. | Make loading measurably faster in our tests so far. |
| Prepare Graphics Memory Early | Sets up small blocks of graphics memory before they are first used. Uses a little more memory. | Change the picture, or show a measurable gain yet. |
| Extra Memory (8 GB Consoles) | Only for a Switch that was fitted with 8 GB: lets the game use about 550 MB more. The console's graphics driver takes no more than 4 GB in all. Off, the game keeps to what a normal Switch has. | Change anything on a normal Switch. It has not been tested on a console with 8 GB. |
| Frame Generation (LSFG) | Shows one computed picture between two real ones, with the FPS limit at 30. | Make the game itself faster; buttons react a little later. |

### Experimental Frame Generation (LSFG)

Leave this off for regular play. It can cause input lag, uneven motion,
visual glitches or instability. You need your own licensed copy of Lossless
Scaling; the version Steam installs today works. No DLL or generated shaders
are included.

1. In the desktop app (Windows, macOS, or Linux), open **Settings → Frame
   Generation Files** and select **Choose Lossless.dll**. It is in the folder
   of Lossless Scaling. In Steam, right-click the program, then select
   **Manage → Browse Local Files**. On a Mac, copy that file over from the
   computer where Lossless Scaling is installed.
2. The app makes the files in a few seconds and checks them. Nothing is sent
   to anyone.
3. Connect your Switch, then select **Copy the Files to the Switch**.
4. In the PKP2NX app on the Switch, set **FPS Limit** to 30 under **Graphics Settings**,
   then turn on **Extras → Experimental → Frame Generation (LSFG)** and restart
   the game.
   If the cache fails to load, generation switches off for that run.
   To stop testing, turn the option off and restart.

The PKP2NX app can also make the files on the Switch, without the desktop app:

1. Copy `Lossless.dll` into the folder `switch/pkp2nx/lsfg` on the SD card. The
   app also finds it in `config/lsfg`, where some other Switch projects have it.
2. Close the game and open PKP2NX. If it says later that there is not enough
   memory, hold **R** while you start any game, and open PKP2NX in the homebrew
   menu that appears.
3. Select **Extras → Experimental → Make the Files** and keep the app open until
   it is done. Files from before stay in use until the new ones are complete.

### Sending Logs to a Private Receiver

Sending is optional. No receiver is configured by default. The Switch button
requires a build with the updater included. On configured systems, use **Something Wrong? → Logs → Send Logs to Developer** on the Switch
or **Something Wrong? → Fetch Logs → Send Logs** in the desktop app. Check the server address
in your private `logs.ini` before confirming. Text logs can contain addresses and serial numbers.
The receiver returns a report ID. Keep the configuration and reports private.

## Updates (App Settings → Updates)

Off until you turn it on; then it connects only when you press **Check for Update**, and only to this
project's GitHub releases. Updates are signed with the release key and checked before anything is
installed. You still press Install; settings closes, swaps the files and keeps the old ones.

- **One settings app:** the app is `PKP2NX.nro`. An old copy named `Ounce2NX.nro` (from before the
  rename) is backed up and removed by an update, and put back by Undo or Rescue.
- **Install:** before downloading, the console copies the files it will replace into its recovery kit
  (`/switch/PKP2NX-Rescue/`). **Undo Last Update** puts them back; if settings itself will not open, open
  the **PKP2NX Rescue** app and hold A: it goes back to the previous version from the same kit. Saves and
  settings stay as they are.
- **Keep This Update:** ends Undo for the installed update. On a setup that still has the old folder
  `/switch/ounce2nx`, this lets the folder be renamed to `/switch/pkp2nx` at the next game start; the
  page shows where that stands (`docs/usage.md`, "The folder's old name").
- **Test Builds On / Off:** on, the check offers the newest test build (a pre-release, signed like a full
  release). Off, it offers the newest full release again, even when that is older than the test build you
  have; installing it replaces the test build.
- **App and game are different versions:** the settings app and the game part belong together. If only one of them
  was replaced, for example by a homebrew store, the app says so when it opens and on this page. **Check for
  update** then installs what is missing. The app goes by the last start of the game, so after you install the
  game again the message can stay until you start it once.
- **Copied a newer version from the PC after an update here?** That version is taken as it is: Undo and Keep
  end, the files from before stay in `updates/`, and the next check works as usual.
- **Game version 2.0.1a:** updates on the console are for game version 3.0.0. With 2.0.1a, get the new PKP2NX
  with the desktop app and copy the game to the console again. The page says so, too.
- **When the PC is needed:** a release that changes the shader compiler (your shader packs must be rebuilt
  with the desktop app first), a release marked "PC needed", or a card whose update history is missing.

## Troubleshooting (for Bug Reports; Slows the Game)

Leave these off to play. They exist so a log can show what went wrong:
**Diagnostics**, **Time Every Draw**, **Glitch Capture**, **Log Detail**,
**System Call Log**, **Service Call Log**, **Start Mode** and **Close on
Repeated Errors**. None of them improves the game; most slow it down.

## Recommended Clocks

PKP2NX raises a handheld Switch to the retail maximum (CPU 1020 MHz, GPU 460.8
MHz, memory 1331.2 MHz) when the game starts. It does **not** overclock:
anything above that comes from a clock tool you run yourself.

We recommend these for a Switch V1 or Switch Lite in handheld mode:

| | Normal | Recommended |
|---|---|---|
| CPU | 1020 MHz | **1224 MHz** |
| GPU | 460.8 MHz | **768 MHz** |
| Memory | 1331.2 MHz | **1600 MHz** |

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/perf-14-clocks-dark.svg">
  <img alt="Average frame rate by clock speed. Normal clocks: Switch V1 22.2 and Switch Lite 23.8 fps. Memory at 1600 MHz only: 22.5 and 24.6. CPU at 1785 MHz only: 22.2 and 24.5. Recommended clocks: 29.4 and 28.4" src="img/perf-14-clocks-light.svg">
</picture>

If you raise only one, raise the GPU: raising only the memory or only the CPU
made no clear difference. All the numbers are in the
[performance guide](performance.md#clock-speeds).

To set the clocks, use a tool such as Horizon OC. Its makers recommend
[this guide](https://rentry.co/howtoget60fps) (not by PKP2NX). Normal clocks
work, too. Overclocking is at your own risk. If the game crashes or the picture
glitches, go back to normal clocks. We have not measured battery life, long
warm sessions, or other models. The same advice is in the app, under
**Something Wrong?**.
