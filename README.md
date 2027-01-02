# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/github/v/release/jerbanpls/pkp2nx-rw?display_name=release&label=release&color=2ea44f)](../../releases/latest)
[![Total downloads](https://img.shields.io/github/downloads/jerbanpls/pkp2nx-rw/total?label=total%20downloads&color=blue)](../../releases)
[![Star this project](https://img.shields.io/github/stars/jerbanpls/pkp2nx-rw?label=%E2%98%86%20stars&color=gold&style=flat)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

**Play Pokopia on your Switch 1, from your own copy of the game.** PKP2NX is free, open source, and made for
this one game. You must own the game and supply your own dump. No game data is included.

**Download: [PKP1.5](../../releases/latest)** · **[Quick Start](#quick-start)** ·
**[Help on Discord](https://discord.pkp2nx.com)** · **[pkp2nx.com](https://pkp2nx.com/)**

<p align="center">
  <img alt="PKPal2NX logo" src="docs/img/logo.png" width="640">
</p>

**On this page:** [Why PKP2NX](#why-pkp2nx) · [Getting Started](#getting-started) ·
[The Apps](#the-apps) · [What's New](#whats-new-in-pkp15) · [Updating](#updating-to-pkp15) ·
[Performance](#performance) · [Help and Guides](#help-and-guides) · [FAQ](#faq)

## Why PKP2NX

All of the work on PKP2NX goes into Pokopia on the Switch 1. Here is what that gives you.

| | What You Get |
|---|---|
| **Runs on the Console** | The game runs on your Switch 1 itself and starts from the HOME Menu. Nothing is streamed. |
| **Mods in the Game's Own Settings** | A minimap, a building camera, playing as a resident, and more than 20 others. They are off until you turn them on, and **Vanilla Mode** keeps the game exactly as it came. |
| **Playing Together at Home** | Link Play over your home Wi-Fi, and Cloud Islands on your own server. You set up both in the PKP2NX app on your Switch. |
| **Care for Your Save** | Back up and restore on the console. The save editor (beta) backs up first and can undo every change. |
| **Updates You Can Take Back** | Signed updates right on the console. **Undo Last Update** and the separate Rescue app bring the old version back. |
| **Private by Design** | No account and no tracking. [What goes online, and when](PRIVACY.md). |
| **Open About Speed** | We publish our measurements with the console, clocks, and settings behind them, [good and bad](docs/performance.md). |
| **Tested on Real Consoles** | A Switch V1, a Switch V2, and a Switch Lite. [What we have not tested](docs/known-limits.md). |

## Getting Started

### What You Need

- A Switch 1 with Atmosphère and signature patches
- Firmware 22.5.0, the version PKP2NX is tested on. On 19.0.1, the game did not start on the one
  console we tried
- Your own dump of the game: its `exefs` and `romfs` folders, or a `.nup` file. Use version 3.0.0
  if you can. Mods, extra settings tabs, and updates on the console do not work with 2.0.1a
- Your console's keys (`prod.keys`). They stay on your computer
- A computer with Windows (64-bit) or Linux, or a Mac with Apple silicon
- A way to copy files to the SD card: an FTP app on the Switch, a USB cable, or a card reader
- On Linux and Mac: ffmpeg, a free program that shrinks the game's movies
  ([movie guide](docs/movies.md)). The Windows app includes it

You do not need a separate NSP installer.

### Quick Start

1. **Get the desktop app** from [Releases](../../releases/latest) or the
   [install guide](https://pkp2nx.com/install): `PKP2NX-windows-x86_64.zip` (Windows),
   `PKP2NX-x86_64.AppImage` (Linux), or `PKP2NX-macos-arm64.zip` (Mac with Apple silicon). See the
   [notes for your system](docs/computer-notes.md).
2. **Choose your keys file:** Go to **Settings → Open Setup**.
3. **Connect Your Switch:** Open **Connection**, choose Wi-Fi (FTP), a USB cable, or an SD card
   folder, then select **Test the Connection**.
4. **Add your dump:** On the first page, select **Choose the Folder**.

   **Want to build the shader pack on your Android phone?** Don't select **Prepare Pokopia**. Follow the
   [Phone App Guide](docs/phone-app.md) instead.

5. **Prepare the game:** Select **Prepare Pokopia**. This makes the title, the shader pack, and the
   movie pack. The first time can take hours. You can stop and continue later.
6. **Copy it:** Select **Copy and Install**.
7. **Install it:** On your Switch, open the PKP2NX app from the Homebrew Menu and select
   **Install**. Then start Pokopia from the HOME Menu.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/pc-home-dark.png">
  <img alt="The first page of the desktop app. The large tile shows the next step, and the four steps are listed below it" src="docs/img/pc-home.png">
</picture>

New to custom firmware? Read the **[Beginner Setup Guide](docs/setup-guide.md)** first. Moving a
save from an emulator, a PC build, or another console? See
**[Moving Your Save](docs/save-transfer.md)**. To copy the files yourself, see
[docs/usage.md](docs/usage.md#copying-by-hand).

## The Apps

You need the first two to play. The phone app is optional. Mods and cheats are in the game's own
**Settings** menu, not in these apps.

| App | Where It Runs | What You Use It For |
|---|---|---|
| **Desktop App** | Windows, Mac, or Linux | Prepares Pokopia from your own dump, builds the shader pack, and copies everything to your Switch. It can also keep copies of your save backups on your computer. **Start here.** |
| **PKP2NX App** | Your Switch | Installs the game's title, changes graphics settings, backs up and edits saves, sets up Link Play and Cloud Islands, and gets updates. |
| **[Phone App (Beta)](docs/phone-app.md)** | Android | Builds the shader pack on your phone, so your computer doesn't have to do the longest step. You still need a computer once, for the game's title. |

<details>
<summary><strong>See Pictures of All Three Apps</strong></summary>

The Switch and desktop pictures come from the apps running on a computer with a test SD card, not from
a console. The phone app pictures come from a real Android phone.

| How the Game Runs | Picture Settings |
|---|---|
| ![Three choices for how the game runs: Prioritize Performance, Prioritize Graphics, and Custom](docs/img/switch-run.png) | ![Picture settings: 3D resolution, upscaling, FPS limit, and dynamic resolution, each with a short note](docs/img/switch-picture.png) |

| Saves on the Switch | Saves on the Computer |
|---|---|
| ![The Saves page on the Switch: Back up now, and a list of three backups](docs/img/switch-saves.png) | ![The Saves page of the desktop app: copy backups to the computer or back to the Switch](docs/img/pc-saves.png) |

**The phone app, step by step** ([guide](docs/phone-app.md)):

| Choose Your Dump | Build the Pack | Save It to the SD Card | Add New Shaders Later |
|---|---|---|---|
| ![The phone app's first page: what you need, and the button to choose the folder with your dump](docs/img/phone-start.png) | ![The phone app while it builds the shader pack, with the progress and a Stop button](docs/img/phone-build.png) | ![The phone app with a finished pack that was saved to the SD card](docs/img/phone-save.png) | ![The phone app offers to add new shaders to a finished pack](docs/img/phone-add.png) |

| Lighter Shaders and Shadows | 4th CPU Core |
|---|---|
| ![Lighter Shaders, texture detail, and shadow settings](docs/img/switch-more.png) | ![RAM compression and 4th CPU core](docs/img/switch-cpu.png) |

| Experimental (Off by Default) | Something Wrong? |
|---|---|
| ![Experimental settings, with Frame generation selected](docs/img/switch-exp.png) | ![The help page: last run, what is running now, and reset](docs/img/switch-wrong.png) |

| Preparing the Game | Copying It to the Switch |
|---|---|
| ![The desktop app while it builds the shader pack](docs/img/pc-prepare.png) | ![The desktop app, ready to copy the game](docs/img/pc-copy.png) |

</details>

## What's New in PKP1.5

- **Much Smaller Shader Pack:** A full pack went from 4.15 GB to 0.97 GB, with every shader still in it.
  [Details](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders Does More:** Less work for the graphics chip. It is on for new players. If you already
  play, it stays the way you had it. [What it does](docs/settings.md#lighter-shaders).
- **New Mods to Try:** Building, getting around, storage, photos, and more, in the list below.
- **Vanilla Mode:** Play Pokopia as it came. Turn it on in **Extras**, or in the desktop app under
  **Settings → Open Setup**.
- **Shader Packs on Your Android Phone (Beta):** The [phone app](docs/phone-app.md) builds the pack from your own dump.
- **Events Through 2027:** Five more events from the game's own calendar are in the **Time** tab.

<details>
<summary><strong>All New Mods, and How to Turn Them On</strong></summary>

All of these are off. In the game, open **Settings → Testing**, turn on **Testing Features**, then turn
on the ones you want. They need game version 3.0.0. [What each one does](docs/settings.md).

| For | Mods |
|---|---|
| **Building** | Building Camera, Free Building, Undo Last Block, Look-At Info |
| **Getting Around** | Auto-Run, Minimap, Resident Finder, Pokedex Teleport, Go Home When Stuck |
| **Keeping Track** | Daily Checklist, Achievements, What's Missing, Item Finder, Legendary Tracker |
| **Storage** | Cheaters Chest, Bigger Portal Pod, Bigger Stacks |
| **Pictures and Colors** | Free Photo Camera, Hide Screen Info, Camera Distance, Color Presets, Colorblind Assist |
| **Fun** | Play as a Resident, Resident Battle, Your Own Music |
| **Cheats** | Free Crafting, Gathering Boost, Longer Food Power-Ups |

**Bigger Stacks:** turn it off, and check that no stack is above 99, before Link Play or before you use
the save without PKP2NX. The game itself cuts larger stacks to 99.

</details>

Every change, and everything from older versions, is in the [changelog](CHANGELOG.md#pkp15).

### Known Issues in PKP1.5

- **Updating From PKP1.4.4 on Windows:** PKP1.4.4 still has the old updater. If it says "the app
  did not close", select **Update Now** again. If a virus scanner holds a file, the update can stop
  halfway. Then [download the new app](../../releases/latest) and extract it over the app's folder.
- **Smaller Shader Pack:** Your Switch can keep the large pack until your next update. As long as **PKP2NX Rescue** can bring back a version from before PKP1.5, that version needs it.
- **New Mods:** They are new, so back up your save first. Please tell us what does not work.
- **Game Version 3.0.1:** Not supported yet. Stay on 3.0.0 for now.

**In progress:** support for game version 3.0.1, and a higher frame rate in busy towns. Plans can change
before release.

<a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Updating to PKP1.5

Your save, settings, and shaders are kept.

1. **Back up your save:** In the PKP2NX app on your Switch, go to **Saves → Back Up Now**.
2. **Update the Switch:** Go to **App Settings → Updates → Check for Update**. If updates are off, select
   **Turn Updates On / Off** first. Open the app once after the update.
3. **Update the computer:** Open the desktop app and accept its update.
4. **Get the smaller pack:** Start the game once. Then, in the desktop app, select **Copy and Install**.

<details>
<summary><strong>Coming From PKP1.4.3 or Older, or Game Version 2.0.1a</strong></summary>

| You Have | Do This |
|---|---|
| **PKP1.4.1 to PKP1.4.3** | The same. **On Windows, download the new desktop app** from the [release page](../../releases) and extract it to a new folder. The **Update Now** button works on Windows from PKP1.4.4 on. |
| **PKP1.4** | On the Switch, open the PKP2NX app and go to **This App → Updates**. If updates are off, select **Turn Updates On / Off** first. Then select **Check for Update**. On Mac and Linux, open the desktop app and accept its update. **On Windows, download the new desktop app** from the [release page](../../releases) and extract it to a new folder. The **Update Now** button works on Windows from PKP1.4.4 on. |
| **PKP1.3 to PKP1.3.2** | On the Switch, open the PKP2NX app and go to **System → Updates**. If updates are off, select **Turn Updates On / Off** first. Then select **Check for Update**. On Mac and Linux, open the desktop app and accept its update. **On Windows, download the new desktop app** from the [release page](../../releases) and extract it to a new folder. The **Update Now** button works on Windows from PKP1.4.4 on. |
| **PKP1.3 to PKP1.3.2, and you use Link Play** | Do the step above. Then, in the desktop app, select **Prepare Pokopia** and **Copy and Install**. On the Switch, open the PKP2NX app and select **Install**. Do this on every console you play with: a console with the old title cannot see one with the new title. |
| **PKP1.2.3 or older** | <a id="updating-to-pkp13"></a>Follow the [PKP1.3 steps](https://pkp2nx.com/install#update-13) once first. They rebuild the title so that your save can grow past 64 MiB. |
| **Game version 2.0.1a** | Update the desktop app, then copy the game to the console again. Updates on the console need game version 3.0.0. |
| **Any of these, for all of Lighter Shaders** | In the desktop app, select **See Every Step → Shader Pack → Build Again**, then **Copy and Install**. It takes minutes with a pack from PKP1.4 or newer, and longer with an older one. |

The app calls this page **App Settings** from PKP1.4.1 on, **This App** in PKP1.4, and **System**
before that.

</details>

## Performance

Measured on our own consoles, in handheld mode, with Pokopia 3.0.0. Yours depends on your settings, your
clock speeds, and where you play.

**New in PKP1.5**

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-pack-dark.svg">
  <img alt="Size of a full shader pack: 4.15 GB before PKP1.5, and 0.97 GB in PKP1.5" src="docs/img/perf-15-pack-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-15-lighter-dark.svg">
  <img alt="Graphics time per frame on a Switch V2 with Lighter Shaders: 41.8 ms with the setting off, and 34.5 ms with it on" src="docs/img/perf-15-lighter-light.svg">
</picture>

Less graphics time does not always mean more frames. Where the processor is the limit, the frame rate stays
the same.

**3D Resolution** (measured with PKP1.4.3)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-143-upscaling-dark.svg">
  <img alt="Average frame rate on a Switch V2 at 1280x720 and at 960x540 with the default upscaling. Standing still: 23.5 and 31.0 fps. Turning the camera: 23.1 and 28.2. Second place: 21.4 and 28.7" src="docs/img/perf-143-upscaling-light.svg">
</picture>

A smaller 3D picture runs faster, and **Upscaling** makes it look clearer.

**Clock Speeds** (measured with PKP1.4)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="Average frame rate by clock speed. Normal clocks: Switch V1 22.2 and Switch Lite 23.8 fps. Memory at 1600 MHz only: 22.5 and 24.6. CPU at 1785 MHz only: 22.2 and 24.5. Recommended clocks: 29.4 and 28.4" src="docs/img/perf-14-clocks-light.svg">
</picture>

We recommend CPU 1224 MHz, GPU 768 MHz, and memory 1600 MHz. PKP2NX does not overclock. You need a
separate clock tool, and it is at your own risk.

How we measured, startup time, frame generation, every setting's cost, and older data: **[performance guide](docs/performance.md)**.

## Help and Guides

Stuck? Ask in the **[Discord](https://discord.pkp2nx.com)**, or [report a bug](../../issues). Bug reports, test
results, and pictures of your island are welcome there. Requests for game files or keys are not.

| Guide | What It Helps With |
|---|---|
| [Beginner Setup Guide](docs/setup-guide.md) | Custom firmware, the SD card, and the first install |
| [Desktop App](docs/gui.md) · [Computer Notes](docs/computer-notes.md) | Every page of the app, and starting it on Windows, Linux, or Mac |
| [Phone App (Beta)](docs/phone-app.md) | Building the shader pack on an Android phone |
| [Settings and Mods](docs/settings.md) | What each setting and mod does, and recommended clocks |
| [Link Play and Cloud Islands](docs/cloud-islands.md) | Playing together at home |
| [Moving Your Save](docs/save-transfer.md) | From an emulator, a PC build, or another console, and back |
| [Movie Guide](docs/movies.md) | Getting ffmpeg on Linux and Mac |
| [Language Packs](docs/language-packs.md) | Community fan translations (not included, not tested by PKP2NX) |
| [Known Limits](docs/known-limits.md) | What does not work yet, and what is untested |
| [FAQ](docs/faq.md) | Common questions and problems |

<details>
<summary><strong>For Modders, Testers, and Developers</strong></summary>

| Page | What Is in It |
|---|---|
| [Making Mods](docs/modding.md) | Code mods, settings, and file overlays |
| [Testing](docs/testing.md) | How to test a build and report what you find |
| [Contributing](CONTRIBUTING.md) | How to send a fix |
| [Building From Source](docs/building.md) | Every step, with the tools you need |
| [Command Line Tools](docs/usage.md) | Working without the desktop app |
| [Game Profiles](docs/profile.md) | What a profile holds |
| [Save Editor](docs/pokohexnx.md) | How it builds its name tables from your own files |
| [Third-Party Licenses](docs/licences.md) | What PKP2NX uses, and under which terms |

**In short:**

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

## Website

| Page | What Is on It |
|---|---|
| [Install Guide](https://pkp2nx.com/install) · [Requirements](https://pkp2nx.com/requirements) | Step by step, with the download list for every release |
| [Features](https://pkp2nx.com/features) · [Performance](https://pkp2nx.com/performance) | What PKP2NX adds, and every measured run |
| [Pokopia Game Guide](https://pkp2nx.com/guide) | A free player guide: skills, habitats, crafting, food, islands, and events |
| [Help](https://pkp2nx.com/help) · [Testing](https://pkp2nx.com/testing) | Answers, and tests to repeat on your console |

## FAQ

<a id="rebuild-141"></a>**Do I have to rebuild the shader pack for PKP1.5?**
No. But for all of **Lighter Shaders**, add the new shaders once: in the desktop app, open **See Every
Step → Shader Pack** and select **Build Again**, then go back to the first page and select **Copy and
Install**. If your pack is from PKP1.4 or newer, that takes minutes. An older pack takes longer. If you
last built it before PKP1.4.1, this also adds **SGSR 1** and **Catmull-Rom**, and **Bilinear +
Sharpening**, the default, then really sharpens the picture below 1280x720.

**An update made things worse. How do I go back?**
**App Settings → Updates → Undo Last Update** puts the previous files back, until you select **Keep
This Update**. If the app does not start at all, open the separate **PKP2NX Rescue** app in the
Homebrew Menu.

**Does it run docked? On an OLED?**
**Docked:** Yes. **OLED:** It should run like the Switch V2, which has the same chip and memory, but we
have not tried one. We test on a Switch V1, a Switch V2, and a Switch Lite.

**Does it work on stock firmware?**
No. The game installs as an unsigned NSP, which needs Atmosphère with
signature patches.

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

More answers: [FAQ](docs/faq.md) and [Help on the website](https://pkp2nx.com/help).

## Support the Project

If PKP2NX works for you, please **star this project** (the ☆ Star button at the top right of this page) and
tell a friend who plays Pokopia. It is free, and it helps other players find it.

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
<summary><strong>Projects PKP2NX Builds On</strong></summary>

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
- [Snapdragon Game Super Resolution](https://github.com/SnapdragonStudios/snapdragon-gsr)
  (Qualcomm): the SGSR 1 upscaler
- [FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR)
  by AMD: enlarging the picture
- [ldn_mitm](https://github.com/spacemeowx2/ldn_mitm)
  (GPL-2.0) by spacemeowx2: Link Play over the home network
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
