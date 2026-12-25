# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

PKP2NX runs **Pokopia** natively on a Switch 1, from your own game
dump. It is made for Pokopia only (3.0.0 and 2.0.1a). It began on
[Ounce2NX](https://github.com/traumzip/Ounce2NX) by traumzip and adds Switch 1 Link Play
(`ldn_mitm`), self-hosted LAN Cloud Islands, mods (3.0.0), a save editor and updates
on the console. In-game events work too, and time travel in the game's own
Settings menu (3.0.0) can even take you to past events. You must own the game and
supply your own dump; no game data is included.

**Latest release: [PKP1.3.2](../../releases/latest)** ·
**Website: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Report a bug](../../issues)**

If PKP2NX works for you, please **star this project** (the ☆ Star button at
the top right of this page). It is free, and it helps other Pokopia players
find PKP2NX.

## Website

| Page | What is on it |
|---|---|
| [Install guide](https://pkp2nx.com/install) | Step by step, and the download list for every release |
| [Requirements](https://pkp2nx.com/requirements) | What you need on the console and the PC |
| [Features](https://pkp2nx.com/features) | What PKP2NX adds, with pictures of the settings app |
| [Pokopia game guide](https://pkp2nx.com/guide) | A free player guide: skills, habitats, crafting, food, events |
| [Help and FAQ](https://pkp2nx.com/help) | Answers to common questions and problems |
| [Performance](https://pkp2nx.com/performance) | Every measured run, with charts and the settings used |
| [Testing](https://pkp2nx.com/testing) | Tests to repeat on your console, and how to report them |

## Community

Join the NX2NX1 Discord at [discord.pkp2nx.com](https://discord.pkp2nx.com): a study and research server about porting NX2 (Switch 2) games to NX1 (Switch 1), mainly for Ounce2NX forks like this one. Bug reports, test results, and fork showcases are welcome. You need your own legally obtained copy of the game. No game files, keys, dumps, or piracy requests are allowed there.

### Help PKP2NX grow

- **Join the Discord** for install help, release announcements and other players to talk to.
- **Star this project** on GitHub (the ☆ Star button at the top right of this page).
- **Tell a friend** who plays Pokopia on a Switch 1: send them [pkp2nx.com](https://pkp2nx.com/).
- **Share what you made:** a screenshot or clip of your island running on PKP2NX, in the Discord.
- **Send a test result or bug report** ([how](https://pkp2nx.com/testing)). Every report makes the next release better.

## Guides

| Guide | What it helps with |
|---|---|
| [Beginner setup guide](docs/setup-guide.md) | Custom firmware, what you need on the SD card, and the first install, step by step |
| [Movie guide (ffmpeg)](docs/movies.md) | Getting ffmpeg and making the movie pack, click by click (Windows, Linux, Mac). On Windows, PKP1.2.2 and newer bring their own ffmpeg: you can skip getting it there |
| [Moving your save](docs/save-transfer.md) | Bringing a save from an emulator, a PC build or another console |
| [Language packs](docs/language-packs.md) | Using a community fan translation (not tested by PKP2NX, not included) |
| [FAQ](docs/faq.md) | Common questions and problems |

## What's new in PKP1.3.2

PKP1.3.2 installs on the Switch (PKP2NX app, **System → Updates**) or with the
desktop app, with nothing to rebuild. Still on PKP1.2.3 or older? Do the
[PKP1.3 steps](#updating-to-pkp13) once with the desktop app first, so your
save can grow.

- **Community language packs:** a fan translation made as a RomFS mod can be
  copied to the game's `langpack` folder. PKP2NX ships no translations. See
  [docs/language-packs.md](docs/language-packs.md).
- **Mystery Gift from your own gift files**, with Online events on. PKP2NX
  contains no gifts.
- **Copy to the console checks the dump first** and refuses one that never
  finished copying ([#2](../../issues/2)).
- **Testing tab** ([#4](../../issues/4)): Learn all moves also unlocks Jump,
  Dive and the food boosts; new rows **Unlock emotes and photo styles** and
  **Complete the catalog** (recipes, Pokedex, habitats, cooking). Back up
  your save first.
- **Community link** to the Discord server in both apps.

None of these has been tried on a console by the PKP2NX developers yet:
players test them. If something goes wrong, please send your log.

Full list: [CHANGELOG.md](CHANGELOG.md#pkp132).

## Updating to PKP1.3

PKP1.3 lets your save grow as the game needs instead of stopping at 64 MiB,
the cause of saves failing once full ([#5](../../issues/5)). The new sizes are
part of the installed title, so **rebuild the title once and install it
again**. Your save is kept. Back it up with **JKSV** first anyway.

| You use | Do this |
|---|---|
| **Desktop app 1.2.3 or newer** (Windows, Linux, Mac) | Start the app and accept the update. Open **Games → Pokopia** (**Dump** from PKP1.4-pre2 on), build the **title** (it shows as not done), press **Copy the title only**, then install `/switch/pkp2nx/install/Pokopia.nsp` on the Switch with your NSP installer. |
| **Desktop app older than 1.2.3** | Download the app from [Releases](../../releases/latest), start it, then the same steps. |
| **Only the Switch** (System → Updates) | It says this update needs the PC: do the desktop app steps once. Later updates install on the Switch again. |
| **Command line** | `git pull`, `make game PROFILE=games/pokopia`, `sdftp.py push-settings` and `push-game games/pokopia`, then install the title. |
| **New to PKP2NX** | Nothing extra: [Quick start](#quick-start) builds the title with the fix. |

## What's new in PKP1.3

- **Your save can grow** as the game needs (see above), and less memory is
  used while loading and saving.
- **The Testing tab** in the game's own **Settings** stays, **off by default**:
  turn on **Testing features** to see it. It has Building time skip, Finish
  crafting now, Auto-stack, Weather, Text speed, Time of
  day, Faster walking, Complete item list, Learn all moves, Max friendship, Unlock emotes and photo styles, Complete the catalog,
  Longer days and Add an item. Back up with JKSV before using them, and send
  your log (`/switch/pkp2nx/games/pokopia/logs/last.log`) with reports.
- **Save editor:** move and reaction wheels, Dive and food boosts, and
  unlocking single catalog entries.
- Fixes: Text speed, Faster walking and Longer days are now built in and
  turn on correctly; Mac ffmpeg detection ([#3](../../issues/3)); FTP copies no longer
  stop on "File exists".

Full list: [CHANGELOG.md](CHANGELOG.md#pkp13).

## What's new in PKP1.2.3

**The game's own icon, and a desktop app that updates itself:**

- **The game's own icon is used by itself.** If you have not chosen an icon,
  your dump's own icon is used when you build the title, so the home screen no
  longer shows a gray "?". A picture you choose yourself always wins.
- **The desktop app updates itself.** It checks for a new version when it
  starts (turn this off in Settings, **Check at start**), asks first, then
  installs it and starts again. Your settings and games stay, and the previous
  version is kept. This works from PKP1.2.3 on, so download 1.2.3 itself by
  hand one last time.
- **WebP, HEIC and AVIF pictures work as icons.** Phones and browsers often
  save these, even with a .jpg name. The app converts them with ffmpeg (the
  Windows app brings its own; Linux and Mac use yours).
- **Deleting the work folder no longer makes steps look undone,** and it never
  removes the movie pack from the Switch. The console keeps its copy, and only
  the title needs building again.
- **New button: Copy the title only.** On the Title step, it sends just the
  title (with its small settings app), for example after choosing a new icon,
  without touching the packs on the console.

**Do I need it?** Update if your game shows a gray "?" on the Switch home
screen, if you want the desktop app to update itself from now on, or if you are
new to PKP2NX. You can skip it if your game already shows its picture and
everything works. The game itself did not change. Steps to fix the gray "?" are
in the [release notes](../../releases/latest).

**What's next:** With these bugs out of the way, the next updates will focus
on quality-of-life and performance improvements, unless something urgent comes
up that needs fixing first.

<details>
<summary><strong>New in PKP1.2.2</strong></summary>

**Smoother setup and updates**, both found thanks to a player's reports:

- **The Switch's Updates page works after a desktop install.** On a game
  installed with the desktop app, **System → Updates** stopped with "PC needed.
  Check the Atmosphere override folder." It now goes ahead, and every other
  "PC needed" message says what is missing.
- **ffmpeg comes with the Windows app,** so the movie pack needs nothing
  installed by hand. Linux and Mac: the [movie guide](docs/movies.md).
- **Do I need it?** New players, anyone without a movie pack, and anyone who
  saw that "PC needed" message: yes, install it once with the desktop app.
  Already playing fine with your movie pack made: no need to update now.

</details>

<details>
<summary><strong>New in PKP1.2.1 and PKP1.2.1.1</strong></summary>

- **PKP1.2.1.1 (desktop app):** with DLC, "Game data: Changed since the copy"
  no longer stays after every copy; copying over USB on Windows no longer
  stops with a "Windows MTP rename" error.
- **Item editor switch fixed.** In the Cheats tab it could stay on "Off" while
  it was on (issue #1). Every switch now shows what it is set to.
- **A clear message when the game files on the SD card are incomplete.** A
  copy that stopped part way used to give a black screen and a return to the
  HOME menu (issue #2). Now the Switch says how many game files are missing
  and asks you to run **Copy to the console** again.
- **Frame generation (experimental): less stutter.** Each frame waited about
  27 ms for the graphics chip; that wait should be gone. Not yet tested on a
  Switch; frame generation stays off by default.

</details>

<details>
<summary><strong>New in PKP1.2</strong></summary>

- **Updates on the console.** In the PKP2NX settings app, **System → Updates**
  checks for, downloads and installs signed updates without the PC. It keeps a
  copy of the files it replaces, so **Undo last update** and the separate
  **PKP2NX Rescue** app can go back, and **Keep this update** ends that once you
  are happy. An update that needs new shader packs is installed with the
  desktop app instead. Coming from PKP1.1, install PKP1.2 once with the
  desktop app: the PKP1.1 settings app cannot update itself. The desktop app
  also tells you when a newer version is out (Settings → Updates).
- **PokoHexNX save editor (experimental).** A new **Save editor** tab, ported
  from [PokoHex](https://github.com/berichan/PokoHex) by berichan (GPL-3.0). It
  opens a JKSV backup and writes your changes as a **new** backup next to it;
  your game save and the chosen backup are never changed. Keep the original
  until you have checked the game. It has not yet been tested by restoring an
  edited backup on a console.
- **Time tab redone, with a time zone row,** so dates, times and events use
  your local time. **Cheats tab** with sliders for coins and the Water Gun
  area.
- **Windows first.** The Windows app is now the main way to use PKP2NX on
  Windows; the Linux app under WSL2 is the fallback.
- **The folder is now `/switch/pkp2nx`.** Older setups keep `/switch/ounce2nx`
  until PKP2NX renames it by itself after an update is kept (details in
  [docs/usage.md](docs/usage.md)).
- **1% and 0.1% lows** in the performance log, for performance reports.
- **Console language (experimental).** The game starts in the console's
  language. Not yet tested on a console.

</details>

The full list is in [CHANGELOG.md](CHANGELOG.md).

## Getting started

### What you need

- A Switch 1 with Atmosphère, signature patches and an NSP installer
- Firmware: PKP2NX is tested on 22.5.0. On the one console we tried with
  19.0.1, the game did not start
- Your own dump of the game: its `exefs` and `romfs` folders, or a `.nup`
  file. Use version 3.0.0 if you can: with 2.0.1a there are no mods, no extra
  tabs in the game's Settings and no updates on the console
- Your console's keys (`prod.keys`)
- A PC with Windows x64 (Linux under WSL2 is the fallback), Linux, or a Mac with Apple silicon
- A way to copy files to the SD card: an FTP app on the Switch, USB, or a
  card reader
- ffmpeg, a free program the app uses to shrink Pokopia's movies: see the
  [movie guide](docs/movies.md) (about 5 minutes). On Windows, PKP1.2.2 and newer bring their own ffmpeg:
  skip this there.

### Quick start

1. Download the desktop app from [Releases](../../releases/latest) or the
   [install guide](https://pkp2nx.com/install):
   `PKP2NX-windows-x86_64.zip` (Windows), `PKP2NX-x86_64.AppImage` (Linux) or
   `PKP2NX-macos-arm64.zip` (Mac with Apple silicon). Start it (notes for each
   system below).
2. In **Setup**, choose your keys file.
3. In **Console**, choose how to reach the SD card (FTP, USB or an SD card
   folder) and test the connection.
4. In **Games** (**Dump** from PKP1.4-pre2 on), open your game and follow its steps: choose the dump,
   build the title, build the shader pack and the movie pack, copy
   everything to the console. The movie pack needs ffmpeg: the
   **[movie guide](docs/movies.md)** shows how to get it (on Windows,
   PKP1.2.2 and newer bring their own).
5. On the Switch, install `/switch/pkp2nx/install/<Name>.nsp` with your
   NSP installer (on a setup made before PKP1.2, `/switch/ounce2nx/install/`
   until the folder is renamed). Then start the game from the home screen.

Each game's settings are in the **PKP2NX** app in the homebrew menu; from
PKP1.2 on, the same app installs later updates (**System → Updates**). New to
custom firmware? Read the
**[Complete Beginner Setup Guide](docs/setup-guide.md)** first. Moving a save
from an emulator, a PC build or another console:
**[Moving your save](docs/save-transfer.md)**. Copying the files yourself:
[docs/usage.md](docs/usage.md#copying-by-hand).
Community language packs (fan translations, not tested by PKP2NX, not
included): [docs/language-packs.md](docs/language-packs.md).

<details>
<summary><strong>Windows notes</strong></summary>

1. Download `PKP2NX-windows-x86_64.zip` from [Releases](../../releases) and
   extract it to a simple ASCII-only path (for example `C:\PKP2NX`, avoiding
   spaces or non-ASCII characters in the path).
2. Run `bin\pkp2nx-gui.exe`. If Windows Defender SmartScreen warns about
   an unsigned app, click **More info** -> **Run anyway**.
3. Use **FTP**, **USB (MTP)**, or an **SD card folder** in **Console**.

</details>

<details>
<summary><strong>Windows through WSL2 (fallback)</strong></summary>

If the Windows app gives you trouble, run the Linux AppImage in WSL2 with
Ubuntu instead.

- The window needs the OpenGL drivers:
  `sudo apt install libgl1-mesa-dri`
- File dialogs need zenity: `sudo apt install zenity`. Without it, you type
  the path. A Windows path like `D:\switch\prod.keys` works too.
- Movie re-encoding needs ffmpeg: `sudo apt install ffmpeg` ([movie guide](docs/movies.md))
- WSL2 gets half of your PC's memory. If a shader pack build runs out of
  memory, give WSL2 more in WSL Settings and restart it with
  `wsl --shutdown`.
- Keep your dump in the Linux file system, for example in your home folder.
  Reading from `/mnt/c` is slow.
- USB copying is tested on Linux, not in WSL2.

</details>

<details>
<summary><strong>Linux notes</strong></summary>

Make the AppImage runnable once, then start it:

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>macOS (Apple silicon) notes</strong></summary>

> Requires an Apple silicon Mac (arm64) on macOS 13 or newer. The Mac download
> can arrive a little after the Windows and Linux files, when GitHub has no Mac
> build machine free. Nobody has reported on a real Mac yet: reports are welcome.

1. Download `PKP2NX-macos-arm64.zip` from [Releases](../../releases) and unzip
   it (put `PKP2NX.app` into `~/Downloads` or `/Applications`).
2. Because the app uses ad-hoc signing only, clear macOS quarantine once in
   Terminal before opening it the first time:

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(If you moved `PKP2NX.app` to `/Applications`, run
   `xattr -cr /Applications/PKP2NX.app` instead.)*
3. Open `PKP2NX.app`. Use **FTP** or an **SD card folder** in **Console**
   (macOS has no built-in MTP driver for USB copying).

</details>

## Pokopia game guide

The website has a free player guide to Pokopia, written in our own
words and checked against several player guides:

- [Overview](https://pkp2nx.com/guide): first steps, the story areas in
  order, Palette Town, ranks, and what opens after the credits.
- [Skills](https://pkp2nx.com/guide-skills): the moves other creatures
  teach your Ditto, who teaches each one, and how to unlock it.
- [Habitats and Mosslax](https://pkp2nx.com/guide-habitats): how
  habitats work, the hard ones with drawn diagrams, waking Mosslax and its
  food boosts.
- [Crafting and power](https://pkp2nx.com/guide-crafting): Lumber,
  Bricks, Paper, Ingots, Glass, Concrete and Tinkagears, electricity and paint,
  with diagrams of each crafting chain.
- [Food and farming](https://pkp2nx.com/guide-food): crops, cooking
  recipes and which move each dish powers up.
- [Islands, events and DLC](https://pkp2nx.com/guide-islands): Dream and
  Cloud Islands, every event so far, the expansions and the game versions.

## Performance

Measured on the maintainer's two consoles in normal play (towns, menus, Link
Play, Cloud Islands), from PKP2NX's own logs: **55 sessions, about 5.8 hours,
handheld, Pokopia 3.0.0, December 16 to 17, 2026.** A reference point, not a
promise: your numbers depend on your settings, your overclock and where you play.

**Newer runs at fixed clocks (December 18 to 19, 2026, Switch V1, handheld):**
with the CPU at 1224 MHz, the GPU held at 768 MHz and RAM at 1833 MHz, and
frame generation off, the V1 holds the 30 fps limit (about 29.9 fps on
average, 96 to 97% of frames on the 30 fps beat). With frame generation on it
averaged 25.7 to 27.8 fps. Every run is listed on the website's
[performance page](https://pkp2nx.com/performance).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-runs-fps-dark.svg">
  <img alt="Average frame rate per run: runs C to F with frame generation off and clocks held at 29.9 to 30.0 fps; runs A and B with frame generation on at 27.8 and 25.7 fps" src="docs/img/perf-runs-fps-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-runs-beat-dark.svg">
  <img alt="Share of frames on the 30 fps beat per run: 95.9 to 96.8% for runs C to F, 15.5% and 3.9% for runs A and B with frame generation on" src="docs/img/perf-runs-beat-light.svg">
</picture>

<details>
<summary><strong>The earlier survey on both consoles (December 16 to 17)</strong></summary>

The earlier survey, on both consoles:

| | Switch V1 (Erista) | Switch Lite (Mariko) |
|---|---|---|
| Average frame rate | **28.9 fps** | **28.7 fps** |
| Frames on time for 30 fps (34 ms or less) | 89.6% | 97.4% |
| Visible hitches (frames over 50 ms) | 0.65% | 0.19% |
| GPU busy per frame (of 33.3 ms at 30 fps) | 18.1 ms | 19.7 ms |
| Overclock (Horizon OC 2.6.2) | CPU stock, GPU governor on, RAM 1833/1866 MHz | CPU stock, GPU governor on, RAM 2000 MHz |

**Settings used:** render 1280x720, Upscaling Sharp, FPS limit 30, dynamic
resolution on (down to 704x396), texture size 512, texture detail 256 color,
RAM compression on, fourth core: service. Firmware 22.5.0, Atmosphère 1.12.3.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-fps-dark.svg">
  <img alt="Average frame rate per session: almost all sessions between 26 and 30 fps on both consoles" src="docs/img/perf-fps-light.svg">
</picture>

**How to read it:** each dot is one play session. 30 fps is the cap, so dots
near the line mean the game held its target. "On time" counts frames shown at
the 30 fps beat: the Lite holds it more steadily, while the V1 more often shows
a frame one refresh late (34-50 ms). The GPU has room to spare at these
settings, so missed frames come from CPU time and loading, not the GPU.

All charts, the frame-time spread, every session and how to make the same
charts from your own logs: **[docs/performance.md](docs/performance.md)**.

</details>

## The settings app

The PKP2NX settings app on the console groups each game's settings and says,
under each row, what it does and does not do. The full list is in
[docs/settings.md](docs/settings.md). The **Experimental** switches are
off by default and unproven. These are screenshots of the PKP1.2 app's desktop
build on a test SD card, not photos of a console (the title ID is a
placeholder). The Updates page (System → Updates) exists only on the console,
so it is not shown here.

![The game's page: the top of the Pokopia tab with the Graphics rows](docs/img/settings-top.png)

<details>
<summary><strong>More screenshots</strong></summary>

| Graphics | Memory and CPU |
|---|---|
| ![Graphics rows: upscaling, FPS limit, dynamic resolution, lowest resolution, texture size](docs/img/settings-graphics.png) | ![Memory and CPU rows: RAM compression and 4th CPU core, each with a does/does not note](docs/img/settings-memory-cpu.png) |

| Experimental (off by default) | Save editor |
|---|---|
| ![Experimental section: Read ahead, Prepare small GPU pools early (on here, as on the test console) and Frame generation](docs/img/settings-experimental.png) | ![Save editor tab: inspect the latest JKSV backup, or open the experimental save editor](docs/img/settings-save-editor.png) |

![System tab: Recommended clocks, HOME menu icons and Logs](docs/img/settings-system-clocks.png)

</details>

## Known limits

- **Pokopia only**, updates 3.0.0 and 2.0.1a. No other game is supported; for other games, use [Ounce2NX](https://github.com/traumzip/Ounce2NX).
- **Game version 2.0.1a** has the game, Link Play, the picture settings and the
  save editor. It has no mods, no extra tabs in the game's Settings and no
  updates on the console: those need 3.0.0.
- **Tested on firmware 22.5.0**, on three consoles: a Switch V1 (Erista), a
  Switch V2 and a Switch Lite (both Mariko), all with Atmosphère 1.12.3 on
  emuMMC. OLED, other firmware and docked play are untested.
- **Firmware 19.0.1:** PKP1.3.2 stopped at the start on the one Switch V2 we
  tried, twice out of two. The same console started it after its update to
  22.5.0. Before you update, make sure your Atmosphère supports that firmware.
- **Firmware 20.5.0** works offline, but it cannot connect to a console on
  22.5.0 for Link Play or Cloud Islands: 22.5.0 changed the network protocol
  (it added what Switch 2 compatibility needs).
- **Link Play** is tested only through `ldn_mitm` over home Wi-Fi, with two
  consoles. Local wireless without `ldn_mitm` and more than two players are
  untested.
- **Cloud Islands** works only with your own `pkp2nx-cloud-server` on your
  home network. There is no internet play and no connection to official
  servers; never expose the server to the internet.
- **Performance:** aims for 30 fps at 720p; dynamic resolution lowers the
  picture in busy scenes. Overclocking (Horizon OC) helps but is optional.
  Measured numbers: [Performance data](#performance).
- **PC side:** Windows x64, Linux, or macOS Apple silicon. The Mac download can arrive a little after the others, when GitHub has no Mac build machine free; nobody has reported on a real Mac yet.
  On Windows, WSL2 with the Linux app is the fallback. The native Windows
  app has no test record on a console yet.
- **Save editor and console language** are experimental and not yet tested
  on a console.
- **You build your own title:** releases contain the tools, never the game.
  The first shader pack build takes a while and a good amount of RAM.

## FAQ

**How do I update PKP2NX?**
Open the PKP2NX app in the homebrew menu, then **System → Updates**. It
installs signed updates without the PC. Coming from PKP1.1, install PKP1.2
once with the desktop app first. **PKP1.3 is the exception:** it needs the
desktop app once to rebuild the title ([Updating to PKP1.3](#updating-to-pkp13)).

**Do I need to do anything for PKP1.3?**
Yes, once: rebuild the title with the desktop app and install it again, so
your save can grow past 64 MiB. Your save is kept. Steps for each setup:
[Updating to PKP1.3](#updating-to-pkp13).

**My save failed with "not enough free storage space".**
That is the 64 MiB limit PKP1.3 removes ([#5](../../issues/5)). Back up with
JKSV, then update and rebuild the title as above.

**An update made things worse. How do I go back?**
**System → Updates → Undo last update** puts the previous files back, until
you press **Keep this update**. If the settings app does not start at all,
open the separate **PKP2NX Rescue** app in the homebrew menu.

**The game shows a black screen and goes back to the HOME menu.**
From PKP1.2.1, the Switch tells you when game files on the SD card are
missing: run **Copy to the console** in the desktop app again. If the screen
just stays black, the console has no shader pack yet: build it and copy it.

**The game's clock or an event starts hours off.**
Set the **Time zone** row in the Mods menu's Time tab to your console's time
zone (PKP1.2 and later, game version 3.0.0).

**Does it run docked? On an OLED?**
Both are untested. It is tested handheld on a Switch V1 and a Switch Lite.

**Does it work on stock firmware?**
No. The game installs as an unsigned NSP, which needs Atmosphère with
signature patches.

**Why do I need my console's keys?**
Only to pack the title (NSP) on your PC. Never share your keys.

**Where can I get the game, keys or a dump?**
Not here. Use only dumps of games you own, on a console you own. Requests
for game files, keys or dumps are closed.

**What is PKPal, and does it work with PKP2NX?**
PKPal is a separate project by the same developer, for Linux, Android, Windows
and macOS. The two work together: PKPal supports standard saves from PKP2NX
(back up your save first), and from PKP1.4-pre1 and PKPal 1.0.0-pre1 on you can
visit each other over Link Play on your home network. Tested between a Switch V1
and an Android phone, in both directions, with a development build. You only
need the one for the device you play on. What PKPal is based on, and its
website: [PKPal on the help page](https://pkp2nx.com/help#faq-14-pkpal).

More answers: [Help and FAQ on the website](https://pkp2nx.com/help) and
[docs/faq.md](docs/faq.md).

## Documentation

- Problems and ideas: open an issue (the Issues tab); to send a fix, see [CONTRIBUTING.md](CONTRIBUTING.md)
- [docs/setup-guide.md](docs/setup-guide.md): step-by-step beginner guide, tested CFW stack, and what is/isn't needed
- [docs/movies.md](docs/movies.md): get ffmpeg and make the movie pack, click by click
- [docs/cloud-islands.md](docs/cloud-islands.md): LAN Link Play and self-hosted Cloud Islands setup
- [docs/gui.md](docs/gui.md): the desktop app
- [docs/settings.md](docs/settings.md): what each setting in the PKP2NX app does and does not do, and recommended clocks
- [docs/usage.md](docs/usage.md): the command line tools
- [docs/building.md](docs/building.md): building from source
- [docs/profile.md](docs/profile.md): game profiles
- [docs/modding.md](docs/modding.md): making mods (code mods, settings, file overlays) without a title or shader rebuild
- [docs/pokohexnx.md](docs/pokohexnx.md): how the save editor builds its name tables from your own game files
- [docs/save-transfer.md](docs/save-transfer.md): moving your save from an emulator, a PC build or another console to a Switch 1, and back
- [docs/performance.md](docs/performance.md): measured frame rates, frame times and GPU load, with the settings used
- [docs/faq.md](docs/faq.md): questions and answers
- [docs/testing.md](docs/testing.md): how to test a build and report what you find
- [docs/licences.md](docs/licences.md): third-party licenses

## Building from source

<details>
<summary><strong>How to build PKP2NX yourself</strong></summary>

You build on Linux (x86-64) or in WSL2. Install first:

- devkitPro, and with it
  `sudo dkp-pacman -S devkitA64 libnx deko3d uam switch-glm switch-tools`
- the packages for your Linux from
  [docs/building.md](docs/building.md#prerequisites)
- the .NET 10 SDK, if you want to build shader packs

After that, in the folder of your clone:

```bash
./scripts/bootstrap.sh
source scripts/env.sh
make shader-tools
make gui
```

`bootstrap.sh` builds the runtime (`build/pkp2nx-game.nso`) and the settings app
(`build/PKP2NX.nro`); the last two lines are for the shader tools and the desktop
app. Each step is explained in [docs/building.md](docs/building.md), and working
without the desktop app in [docs/usage.md](docs/usage.md).

</details>

## Legal

PKP2NX is for people who own the game. The dump you use must come from a game
you own, and the console must be yours.

PKP2NX contains no game files, keys, certificates, or Nintendo code. Your keys
stay on your PC and are only used to pack the title. What you build from your
dump (titles, shader packs, movie packs) contains game data, so don't share it.

Self-hosted Cloud Islands support is strictly for private local-network play on
hardware you control; it does not connect to official Nintendo online services
or bypass console bans. Keep Nintendo servers blocked on emuMMC
(`127.0.0.1 *nintendo*`).

Issues that ask where to get a game, keys or a dump are closed.

PKP2NX is an independent project. It is not affiliated with, endorsed by or
sponsored by Nintendo, Creatures Inc., GAME FREAK inc. or The Pokémon
Company. Nintendo Switch is a trademark of Nintendo. Pokémon, Pokopia and
other game and company names are trademarks of their respective owners; they
are used here only to say which games PKP2NX works with. The screenshots show
PKP2NX's own settings screens, drawn with an open-source font; they contain
no game art.

## Credits

<details>
<summary><strong>Projects PKP2NX builds on</strong></summary>

- [Ounce2NX](https://github.com/traumzip/Ounce2NX) (MIT) by traumzip and everyone who sent code there: the
  foundation. PKP2NX began as a copy of it, and its code has been written anew
  since. Thank you
- [nxnative](https://github.com/seedds/nxnative): how to talk to the video decoder,
  how Switch 2 shaders are decoded, the design of the shader extractor, and
  reading CRA archives
- Ryujinx: the library that translates the shaders
- [devkitPro](https://devkitpro.org/) with
  [libnx](https://github.com/switchbrew/libnx), deko3d and uam: the compilers, the
  system library and the graphics
- [Atmosphère](https://github.com/Atmosphere-NX/Atmosphere): how the console's
  kernel behaves
- [nx-hbloader](https://github.com/switchbrew/nx-hbloader): loading a program's code
- [FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR)
  by AMD: enlarging the picture
- [libvpx](https://chromium.googlesource.com/webm/libvpx): decoding the movies
- [P4rfa1t/Ounce2NX](https://github.com/P4rfa1t/Ounce2NX) (MIT): native
  Windows support, packaging design, the RomFS read-ahead window and the
  small GPU pool pre-mapping
- [cycalo/Pokopia-Editor](https://github.com/cycalo/Pokopia-Editor)
  (GPL-3.0-or-later): Unlimited Crafting Storage Range mod
- Doker (MIT): Simple Cheats mod
- FXAA 3.11 by Timothy Lottes: the way edges are smoothed
- [borealis](https://github.com/xfangfang/borealis),
  [SDL2](https://libsdl.org), [stb](https://github.com/nothings/stb) and
  [IBM Plex](https://github.com/IBM/plex): what our two apps draw with
- [hacBrewPack](https://github.com/gayhearts/hacBrewPack) with
  [Mbed TLS](https://github.com/Mbed-TLS/mbedtls): packing the title
- the .NET runtime,
  [python-build-standalone](https://github.com/astral-sh/python-build-standalone) and
  the [AppImage runtime](https://github.com/AppImage/type2-runtime): so that nobody
  has to install anything else

License texts: [docs/licences.md](docs/licences.md).

</details>

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). PKP2NX began on Ounce2NX; its MIT
license is kept with those of the other projects, in
[third_party/licenses](third_party/licenses/Ounce2NX.txt). The companion Cloud Islands server
(`pkp2nx-cloud-server`) lives in a separate GPL-3.0-or-later repository.
