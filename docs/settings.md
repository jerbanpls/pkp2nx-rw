# PKP2NX settings: what each one does and does not do

Open the **PKP2NX** app on the Switch and choose a tile. Changes are saved at
once and apply the **next time the game starts**: close the game from the HOME
menu first. Each row also shows a short note under it. Everything here is per
game, in `settings.ini` in the game's folder ([usage guide](usage.md) lists the
file keys).

| Tile | What is there |
|---|---|
| **Picture** | How the game should run: **Steady speed**, **Always sharp**, or **Custom**, which opens **Graphics**. |
| **Saves** | Back up, restore and edit your save |
| **Extras** | **Events**, **Extras**, **Game options**, **Memory and CPU**, **Experimental** |
| **Something wrong?** | The last run, logs, the HOME menu icons, repair of the title, recommended clocks; and on a page of their own **Reset**, **Troubleshooting**, **Details**, **Remove** |
| **This app** | Colors, updates, about |

Screenshots below are of the app's desktop build, not photos of a console. Some
still show the app before its new look: the rows are the same.

![The top of a game's page (placeholder title ID)](img/settings-top.png)

![Graphics rows](img/settings-graphics.png)

## Graphics

| Setting | Does | Does not |
|---|---|---|
| Render resolution | Sets the size the game draws at (1280x720 at most). Smaller is lighter for the GPU. | Make the picture sharper than 720p. |
| Upscaling | Chooses how a picture smaller than 1280x720 is brought up to 720p. | Do anything at 1280x720: it only matters below 720p. |
| FPS limit | Sets the highest frame rate (default 30). | Make a slow scene faster: it is a ceiling, not a boost. |
| Dynamic resolution | Lets PKP2NX lower the resolution when the game cannot hold the limit. | Go below **Lowest resolution**. Pokopia also has its own resolution control, so the effect may be small. |
| Lowest resolution | Sets how far dynamic resolution may drop. | Do anything while dynamic resolution is off. |
| Texture size | Sets the largest texture size. Smaller leaves more free memory. | Change models or lighting. Low sizes look blurrier. |

Rows that do nothing under your current choices show their note in orange.

## Memory and CPU

| Setting | Does | Does not |
|---|---|---|
| RAM compression | When memory runs short, packs away memory the game is not using, with short pauses. | Add memory, or change anything while memory is not short. |
| 4th CPU core | Lets part of the game use the console's 4th core, which a Switch 1 game normally cannot. *Runtime*: the graphics helper only. *Runtime + game*: also game threads that ask for it. | Change clock speeds. |

## Game options, Events, Extras

- **Game options:** the game's own swaps, listed by the game's profile. Each
  row's note says what it changes.
- **Events:** **Online events** tells the game a network and a checked clock
  exist so dated events unlock. It does not send anything over the network
  unless you set up a self-hosted Cloud server ([guide](cloud-islands.md)).
- **Loading screen** shows a picture while the game starts, in place of its
  black screen. *Ditto*, the default, is the game's own loading screen: your
  Switch saves it from the game's screen the first time you load a world, and
  shows it from the next start on. Until then you see *Light*. *Light* and
  *Dark* are pictures by PKP2NX.
  The saved file, `loading-ditto.bin` in the game's folder, stays on your card;
  delete it to have it saved again. *Off* leaves the game's own black screen. It
  does not make the start shorter. The desktop app has the same choice under
  **Settings**, **Open Setup**.
- **Status overlay** shows FPS, memory and log lines on the screen. It does
  not change how the game runs, apart from the small cost of drawing it.
- **Video recording** lets you hold Capture to record. It sets 96 MiB of
  memory aside, so it can leave less for the game.

## Saves

Back up your save, put a backup back, or edit a copy, without another app. Close the game first.

- **Back up now** copies your save to the SD card, into `/switch/pkp2nx/saves/`, and checks the copy.

Press A on a backup for what you can do with it:

- **Restore** replaces your save with that backup. The save you have now is
  always backed up first; it appears in the list as **Before a restore**. If the app is closed or
  the power goes during a restore, your save stays as it was or is the restored one, never a mix.
  Open the Saves page again and it tells you.
- **Edit a copy** opens the save editor. It saves your changes as a new backup;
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

Read ahead and Prepare small GPU pools early come from P4rfa1t/Ounce2NX
(MIT). Neither has a measured speed gain. Disable experimental options if
loading, picture quality or stability gets worse.

| Setting | Does | Does not |
|---|---|---|
| Read ahead | Serves small game file reads from a 256 KiB buffer while loading. | Make loading measurably faster in our tests so far. |
| Prepare small GPU pools early | Sets up small graphics memory pools before the game asks for them. Uses a little more memory. | Change the picture, or show a measurable gain yet. |
| Extra memory (8 GB consoles) | Only for a Switch that was fitted with 8 GB: lets the game use the added memory, until the system refuses more. Off, the game keeps to what a normal Switch has: near that, newly loaded textures get smaller. | Change anything on a normal Switch. It has not been tested on a console with 8 GB. |
| Frame generation (LSFG, experimental) | Inserts intermediate images when the game is limited to 30 fps. | Speed up game logic or guarantee a steady 60 fps. |

### Experimental frame generation (LSFG)

Leave this off for regular play. It can cause input lag, uneven motion,
visual glitches or instability. You need your own licensed copy of Lossless
Scaling. No DLL or generated shaders are included.

1. On a Linux PC, run `bash scripts/build-lsfg-prep.sh` from the checkout.
   The script lists the build dependencies at the top.
2. Run `external/bin/o2n-lsfg-prep` with `--dll` followed by the path to
   your own `Lossless.dll` and `--out private/lsfg-cache`.
3. Open the exact directory printed after `cache:`. Back up any existing
   SD card cache first. Copy **the contents** (all numbered `.dksh` files
   and `manifest.bin`) directly into `/switch/pkp2nx/lsfg/cache/`.
   Check that `/switch/pkp2nx/lsfg/cache/manifest.bin` exists.
   An extra folder level or a lone `key.txt` prevents loading.
4. In the settings app, select the game, set the frame limit to 30,
   then enable **Experimental → Frame generation** and restart the game.
   If the cache fails to load, generation switches off for that run.
   To stop testing, turn the option off and restart.

### Sending logs to a private receiver

Sending is optional. No receiver is configured by default. The Switch button
requires a build with the updater included. On configured systems, use **Something wrong? → Logs → Send logs to developer** on the Switch
or **Something wrong? → Fetch logs → Send logs** in the desktop app. Check the server address
in your private `logs.ini` before confirming. Text logs can contain addresses and serial numbers.
The receiver returns a report ID. Keep the configuration and reports private.

![Memory and CPU rows](img/settings-memory-cpu.png)

![Experimental section](img/settings-experimental.png)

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

![Troubleshooting rows](img/settings-troubleshooting.png)

Leave these off to play. They exist so a log can show what went wrong:
**Diagnostics**, **Per-draw GPU timing**, **Glitch capture**, **Log detail**,
**System call log**, **Service call log**, **Start mode** and **Stop on
repeated errors**. None of them improves the game; most slow it down.

## Recommended clocks

PKP2NX raises a handheld Switch to the retail maximum (CPU 1020 MHz, GPU 460.8
MHz, memory 1331.2 MHz) when the game starts. It does **not** overclock:
anything above that comes from a clock tool you run yourself.

Our [published performance data](performance.md) was measured on this setup,
handheld, with Horizon OC 2.6.2:

| | Switch V1 | Switch Lite |
|---|---|---|
| CPU | stock | stock |
| GPU | governor on | governor on |
| Memory | about 1866 MHz | 2000 MHz |

How to set it up: the [guide Horizon OC's makers recommend](https://rentry.co/howtoget60fps)
(not by PKP2NX).

This is a **starting point, not a proven best**: we did not compare it with
other clock settings. Stock clocks work. Overclocking is at your own risk, and
how far memory goes varies by console. If the game crashes or the picture
glitches, go back to stock. The same card is in the app, under
**Something wrong?**.

![The Recommended clocks card, in the app before its new look](img/settings-system-clocks.png)
