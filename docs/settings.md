# PKP2NX settings: what each one does and does not do

Open the **PKP2NX** app on the Switch and choose a tile. Changes are saved at
once and apply the **next time the game starts**: close the game from the HOME
menu first. Each row also shows a short note under it. Everything here is per
game, in `settings.ini` in the game's folder ([usage guide](usage.md) lists the
file keys).

| Tile | What is there |
|---|---|
| **Picture** | How the game should run: **Steady speed**, **Always sharp**, or **Custom**, which opens **Graphics** and **More picture and speed**. |
| **Saves** | Back up, restore and edit your save |
| **Extras** | **Events**, **Extras**, **Memory and CPU**, **Experimental** |
| **Something wrong?** | The last run, logs, the HOME menu icons, repair of the title, recommended clocks; and on a page of their own **Reset**, **Troubleshooting**, **Details**, **Remove** |
| **This app** | Colors, updates, about |

The pictures below come from the app running on a computer, not from a console.

![The first page](img/switch-home.png)

![Graphics settings](img/switch-picture.png)

## Picture: Graphics

| Setting | Does | Does not |
|---|---|---|
| 3D resolution | Sets how many pixels the 3D world is drawn with, 1280x720 at most. Lower is faster and blurrier. **The biggest effect on speed.** | Blur the text: menus are always drawn in full. |
| Upscaling | Chooses how a smaller picture is brought up to 1280x720: FSR 1 (the game's own), Bilinear, or Bilinear + sharpening. | Do anything at 1280x720. |
| FPS limit | Sets the most frames a second the game shows (default 30). | Make a slow scene faster: it is a limit, not a boost. |
| Dynamic resolution | Draws smaller in busy places and at full size again after, to stay near the FPS limit. | Go below **Lowest resolution**. |
| Lowest resolution | Sets how far dynamic resolution may go down. | Do anything while dynamic resolution is off. |
| Largest texture size | Cuts larger textures to this size. | Change much in Pokopia: use **Texture detail** there. |

Rows that do nothing under your current choices show their note in orange.

## Picture: More picture and speed (Pokopia)

| Setting | Does | Does not |
|---|---|---|
| Shadows | Off, Low, Medium or High (the game's). Any shadows cost speed in busy places. | Remove the shadows of clouds. |
| Shadow distance | Sets how far away things still have a shadow. Nearer also makes them sharper. | Do anything while Shadows is Off. |
| Ambient occlusion | Darkens corners and creases a little. | Cost much speed. |
| Texture detail | Sets how sharp surfaces are. Higher takes more memory. *Full* is as sharp as memory allows and gets blurrier when it runs low. | Speed up the game when lowered: it saves memory. |
| Shorter pause when saving | The game stands still for less time while it saves. | Change the save itself. |
| Sound effects code | *Faster* does the same work with less load on the processor. | Change the sound. |

### What they cost, measured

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
| Texture detail 512 | 25.8 | 19.6 | 29 ms |
| Texture detail Full | 28.2 | 22.4 | 27 ms |
| RAM compression off | 26.7 | 21.9 | 29 ms |
| 4th CPU core off | 28.1 | 23.1 | 27 ms |

The same settings differed by up to 2 frames a second from start to start, so a
smaller difference than that says nothing. At these clocks the processor is the
limit in this town, which is why a smaller picture gains so little here. At the
console's normal clocks the size counts for more: 16.2 frames a second at
1280x720, 23.8 at 960x540 and 24.8 at 704x396, on the same Switch Lite.

![Lighter shaders, texture detail and shadows](img/switch-more.png)

### Lighter shaders

Under **Picture**, at the end of **Graphics**. Off by default. A shader is a
small program that tells the graphics chip how to draw something. With this on, three of the game's own shaders are replaced by
edited copies that leave out work you cannot see:

| Edited shader | What it leaves out |
|---|---|
| Fog | The waves at the edge of a fog layer, where that layer cannot reach. |
| Menus and signs | Color corrections that are set to change nothing. |
| Shadows, only with Shadows Off | Sixteen looks for a shadow at each point, when no shadow is drawn. |

**Why:** the graphics chip has less to do, and the picture is meant to stay the same.
On our Switch Lite with Shadows Off (CPU 1224 MHz, GPU 845 MHz, 960x540), a
frame took about 24.3 ms of graphics time instead of 26.6. On a Switch V1 with
Shadows Low, we measured no gain.

**What you need:** a shader pack built with PKP1.4 or newer, and the game
copied to your Switch once with the PKP1.4 desktop app. A new player has both.
With an older pack the setting changes nothing, and the game runs as before.
To add the edited shaders to an older pack, open the shader pack step in the
desktop app and press **Build again**, which can take hours if its work files
are gone. For most players that is not worth it.

The edited copies are made on your computer from your own game. PKP2NX ships
only the short list of changes.

## Extras: Memory and CPU

![Memory and CPU settings](img/switch-cpu.png)

| Setting | Does | Does not |
|---|---|---|
| RAM compression | When memory runs short, packs away memory the game is not using, with short pauses. | Add memory, or change anything while memory is not short. |
| 4th CPU core | Lets part of the work run on the console's 4th core, which a Switch 1 game normally cannot use. *PKP2NX only*: our graphics work. *Shared with the game*: also the game's background work, for more frames where the processor is the limit. *If the game asks*: also threads of the game that ask for it. | Change clock speeds. |

## Extras: Events and Extras

- **Online events** tells the game that it is online and its clock is right, so
  events with a date open. It does not send anything over the network
  unless you set up a self-hosted Cloud server ([guide](cloud-islands.md)).
- **Event** starts the game's clock on the day of an event, each time the game
  starts. The console's own clock stays as it is.
- **Status overlay** shows frames a second and memory in a strip on the screen.
- **Video recording** lets you hold Capture to save the last seconds of play. It
  sets 96 MB of memory aside, so leave it off if memory is short.
- **Console language** starts the game in your console's language, if it has it.
- **Loading screen** shows a picture while the game starts, in place of its
  black screen. *Ditto*, the default, is the game's own loading screen: your
  Switch saves it from the game's screen the first time you load a world, and
  shows it from the next start on. Until then you see *Light*. *Light* and
  *Dark* are pictures by PKP2NX.
  The saved file, `loading-ditto.bin` in the game's folder, stays on your card;
  delete it to have it saved again. *Off* leaves the game's own black screen. It
  does not make the start shorter. The desktop app has the same choice under
  **Settings**, **Open Setup**.

## Saves

![The Saves page](img/switch-saves.png)

Back up your save, put a backup back, or edit a copy, without another app. Close the game first.

- **Back up now** copies your save to the SD card, into `/switch/pkp2nx/saves/`, and checks the copy.

Press A on a backup for what you can do with it:

- **Restore** replaces your save with that backup. The save you have now is
  always backed up first; it appears in the list as **Before a restore**. If the app is closed or
  the power goes during a restore, your save stays as it was or is the restored one, never a mix.
  Open the Saves page again and it tells you.
- **Edit a copy of it** opens the save editor: player, bag, villagers, moves, wheels and catalog. Items
  and villagers are listed by name, from your own game files. It saves your changes as a new backup;
  restore that one to play with them.
- **Delete** removes that backup from the SD card, after a question. It cannot be brought back. The
  save you play with is not touched.

If more than one player has a save, the app asks which one. A player without a save must start the
game once before you can restore to them. JKSV's backups of the game are listed too.

The app never writes over a backup, and deletes one only when you choose **Delete** and confirm.
The PC app can ask for a backup: this app then opens the Saves page by itself and asks you once.

If a backup needs more room than the save has, the save is made larger on the console and stays that
size.

## Experimental (off by default)

Turn these off if loading, the picture or stability gets worse. **Read ahead** and
**Prepare graphics memory early** come from P4rfa1t/Ounce2NX (MIT); neither has a
measured speed gain.

![Experimental settings](img/switch-exp.png)

| Setting | Does | Does not |
|---|---|---|
| Read ahead | Serves small game file reads from a 256 KiB buffer while loading. | Make loading measurably faster in our tests so far. |
| Prepare graphics memory early | Sets up small blocks of graphics memory before they are first used. Uses a little more memory. | Change the picture, or show a measurable gain yet. |
| Extra memory (8 GB consoles) | Only for a Switch that was fitted with 8 GB: lets the game use the added memory, until the system refuses more. Off, the game keeps to what a normal Switch has. | Change anything on a normal Switch. It has not been tested on a console with 8 GB. |
| Frame generation (LSFG) | Shows one computed picture between two real ones, with the FPS limit at 30. | Make the game itself faster; buttons react a little later. |

### Experimental frame generation (LSFG)

Leave this off for regular play. It can cause input lag, uneven motion,
visual glitches or instability. You need your own licensed copy of Lossless
Scaling; the version Steam installs today works. No DLL or generated shaders
are included.

1. On a Linux PC, run `bash scripts/build-lsfg-prep.sh` from the checkout.
   The script lists the build dependencies at the top.
2. Run `external/bin/o2n-lsfg-prep` with `--dll` followed by the path to
   your own `Lossless.dll` and `--out private/lsfg-cache`.
3. Open the exact directory printed after `cache:`. Back up any existing
   SD card cache first. Copy **the contents** (all numbered `.dksh` files
   and `manifest.bin`) directly into `/switch/pkp2nx/lsfg/cache/`.
   Check that `/switch/pkp2nx/lsfg/cache/manifest.bin` exists.
   An extra folder level or a lone `key.txt` prevents loading.
4. In the PKP2NX app on the Switch, set **FPS limit** to 30 under **Picture**,
   then turn on **Extras → Experimental → Frame generation (LSFG)** and restart
   the game.
   If the cache fails to load, generation switches off for that run.
   To stop testing, turn the option off and restart.

### Sending logs to a private receiver

Sending is optional. No receiver is configured by default. The Switch button
requires a build with the updater included. On configured systems, use **Something wrong? → Logs → Send logs to developer** on the Switch
or **Something wrong? → Fetch logs → Send logs** in the desktop app. Check the server address
in your private `logs.ini` before confirming. Text logs can contain addresses and serial numbers.
The receiver returns a report ID. Keep the configuration and reports private.

## Updates (This app → Updates)

Off until you turn it on; then it connects only when you press **Check for update**, and only to this
project's GitHub releases. Updates are signed with the release key and checked before anything is
installed. You still press Install; settings closes, swaps the files and keeps the old ones.

- **One settings app:** the app is `PKP2NX.nro`. An old copy named `Ounce2NX.nro` (from before the
  rename) is backed up and removed by an update, and put back by Undo or Rescue.
- **Install:** before downloading, the console copies the files it will replace into its recovery kit
  (`/switch/PKP2NX-Rescue/`). **Undo last update** puts them back; if settings itself will not open, open
  the **PKP2NX Rescue** app and hold A: it goes back to the previous version from the same kit. Saves and
  settings stay as they are.
- **Keep this update:** ends Undo for the installed update. On a setup that still has the old folder
  `/switch/ounce2nx`, this lets the folder be renamed to `/switch/pkp2nx` at the next game start; the
  page shows where that stands (`docs/usage.md`, "The folder's old name").
- **Test builds on / off:** on, the check offers the newest test build (a pre-release, signed like a full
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

## Troubleshooting (for bug reports; slows the game)

Leave these off to play. They exist so a log can show what went wrong:
**Diagnostics**, **Per-draw GPU timing**, **Glitch capture**, **Log detail**,
**System call log**, **Service call log**, **Start mode** and **Stop on
repeated errors**. None of them improves the game; most slow it down.

## Recommended clocks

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
**Something wrong?**.
