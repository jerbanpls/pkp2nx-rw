# PKP2NX (`pkp2nx-rw`)

[![Latest release](https://img.shields.io/badge/release-latest-2ea44f)](../../releases/latest)
[![Downloads](https://img.shields.io/badge/downloads-all%20releases-blue)](../../releases)
[![Star this project](https://img.shields.io/badge/%E2%98%86-star%20this%20project-gold)](../../stargazers)
[![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.pkp2nx.com)
[![Website](https://img.shields.io/badge/website-pkp2nx.com-informational)](https://pkp2nx.com/)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue)](LICENSE)

**Languages:** [English](README.md) · [Português (Brasil)](README.pt-BR.md) · [Português (Portugal)](README.pt-PT.md) · [Español (Latinoamérica)](README.es-419.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Italiano](README.it.md) · [简体中文](README.zh-Hans.md) · [繁體中文](README.zh-Hant.md) · [日本語](README.ja.md) · [한국어](README.ko.md) · [हिन्दी](README.hi.md) · [Bahasa Indonesia](README.id.md)

PKP2NX runs **Pokopia** natively on a Switch 1, from your own dump of the game. It is made for
Pokopia only (game versions 3.0.0 and 2.0.1a). It adds Link Play on your home Wi-Fi, self-hosted
Cloud Islands, mods, save backups, a save editor, and updates right on the console. You must own
the game and supply your own dump. No game data is included.

PKP2NX began on [Ounce2NX](https://github.com/traumzip/Ounce2NX) by traumzip and has since been
rewritten as its own code.

<p align="center">
  <img alt="PKPal2NX logo" src="docs/img/logo.png" width="640">
</p>

**Latest release: [PKP1.5](../../releases/latest)** ·
**Website: [pkp2nx.com](https://pkp2nx.com/)** ·
**[Report a bug](../../issues)**

If PKP2NX works for you, please **star this project** (the ☆ Star button at the top right of this
page). It is free, and it helps other Pokopia players find PKP2NX.

## The Apps

PKP2NX has three apps. You need the first two to play. The phone app is optional.

| App | Where It Runs | What You Use It For |
|---|---|---|
| **Desktop App** | Windows, Mac, or Linux | Prepares Pokopia from your own dump, builds the shader pack, and copies everything to your Switch. It can also keep copies of your save backups on your computer. **Start here.** |
| **PKP2NX App** | Your Switch | Installs the game's title, changes graphics settings, backs up and edits saves, sets up Link Play and Cloud Islands, and gets updates. |
| **[Phone App (Beta)](docs/phone-app.md)** | Android | Builds the shader pack on your phone, so your computer doesn't have to do the longest step. You still need a computer once, for the game's title. |

Mods and cheats are in the game's own **Settings** menu, not in these apps.

More: [Desktop App](docs/gui.md) · [Switch Settings](docs/settings.md) · [Phone App](docs/phone-app.md)

The Switch and desktop pictures come from the apps running on a computer with a test SD card, not from
a console. The phone app pictures come from a real Android phone.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/switch-home-dark.png">
  <img alt="The PKP2NX app on the Switch, with tiles for Graphics Settings, Saves, Extras, Something Wrong, and App Settings" src="docs/img/switch-home.png">
</picture>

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

<details>
<summary><strong>More Pictures</strong></summary>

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

## Website

| Page | What Is on It |
|---|---|
| [Install Guide](https://pkp2nx.com/install) | Step by step, and the download list for every release |
| [Requirements](https://pkp2nx.com/requirements) | What you need on the console and the PC |
| [Features](https://pkp2nx.com/features) | What PKP2NX adds, with pictures of both apps |
| [Pokopia Game Guide](https://pkp2nx.com/guide) | A free player guide: skills, habitats, crafting, food, events |
| [Help and FAQ](https://pkp2nx.com/help) | Answers to common questions and problems |
| [Performance](https://pkp2nx.com/performance) | Every measured run, with charts and the settings used |
| [Testing](https://pkp2nx.com/testing) | Tests to repeat on your console, and how to report them |

## Community

Join the NX2NX1 Discord at [discord.pkp2nx.com](https://discord.pkp2nx.com): a study and research server about porting NX2 (Switch 2) games to NX1 (Switch 1), mainly for Ounce2NX forks like this one. Bug reports, test results, and fork showcases are welcome. You need your own legally obtained copy of the game. No game files, keys, dumps, or piracy requests are allowed there.

### Help PKP2NX Grow

- **Join the Discord** for install help, release announcements and other players to talk to.
- **Star this project** on GitHub (the ☆ Star button at the top right of this page).
- **Tell a friend** who plays Pokopia on a Switch 1: send them [pkp2nx.com](https://pkp2nx.com/).
- **Share what you made:** a screenshot or clip of your island running on PKP2NX, in the Discord.
- **Send a test result or bug report** ([how](https://pkp2nx.com/testing)). Every report makes the next release better.

## Guides

| Guide | What It Helps With |
|---|---|
| [Beginner Setup Guide](docs/setup-guide.md) | Custom firmware, what you need on the SD card, and the first install, step by step |
| [Movie Guide (ffmpeg)](docs/movies.md) | Getting ffmpeg and making the movie pack on Linux and Mac. The Windows app includes ffmpeg |
| [Moving Your Save](docs/save-transfer.md) | Bringing a save from an emulator, a PC build or another console |
| [Phone App Guide (Beta)](docs/phone-app.md) | Building the shader pack on an Android phone instead of your computer |
| [Language Packs](docs/language-packs.md) | Using a community fan translation (not tested by PKP2NX, not included) |
| [FAQ](docs/faq.md) | Common questions and problems |

## What's New in PKP1.5

- **Much Smaller Shader Pack:** About a quarter of the size, with every shader still in it. A full
  pack went from 4.15 GB to 0.97 GB. New packs are made small. If you have an older one, the desktop
  app makes it smaller the next time you copy to your Switch. [Details](docs/faq.md#can-the-shader-pack-be-smaller).
- **Lighter Shaders Does More:** Lighting and the final picture now need less work from the graphics
  chip. It is on for new players. If you already play, it stays the way you had it.
  [What it does and why](docs/settings.md#lighter-shaders).
- **Vanilla Mode:** Play Pokopia as it came, with no mods, cheats, or extra tabs. Turn it on in
  **Extras**, or in the desktop app under **Settings → Open Setup**.
- **Shader Packs on Your Android Phone (Beta):** No computer for the long step? The new PKP2NX phone
  app builds the pack from your own dump. It has no internet access and never asks for console keys.
  You still need a computer once, for the game's title. [How it works](docs/phone-app.md).
- **Events Through 2027:** Five more events from the game's own calendar are in the **Time** tab. The
  Hide-and-Sneak Contest in January comes first.
- **Safer Updates on Windows:** The app no longer stops halfway when a virus scanner holds a file.
- **Smaller Fixes:** USB copies tell you sooner when the Switch takes nothing, copies with game version
  2.0.1a no longer stop, and Extra Memory is safer on 8 GB consoles.

### New Mods to Try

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

<details>
<summary><b>New in PKP1.4.1 to PKP1.4.4</b></summary>

#### PKP1.4.4

- **Desktop App Updates on Windows:** The **Update Now** button works from this version on. The app
  you have now can't use it yet, so download the new one one more time.
- **Frame Generation Files on Your Switch:** The PKP2NX app can now make them too, without a
  computer app. You still need the Lossless.dll from your own copy of Lossless Scaling.
  [Steps](docs/settings.md#experimental-frame-generation-lsfg).
- **Error When Closing the App:** If you opened the PKP2NX app from its own icon on the HOME Menu,
  closing it sometimes showed an error. We fixed that.
- **USB Mouse Aiming:** The marked block was away from the cursor. It should now be under it.

#### PKP1.4.3

- **One-Button Link Play Support:** On your Switch, open the PKP2NX app, go to **Extras → Link Play
  Support**, select **Install**, and restart your console. The program Link Play needs, **ldn_mitm** by
  spacemeowx2, now comes with PKP2NX.
- **Easy Cloud Islands Setup:** If you run your own island server, go to **Extras → Cloud Islands →
  Your Island Server** and select **Find It for Me**. No files to copy and no restart.
- **Clearer Picture at Lower 3D Resolutions:** Ground and walls keep more detail when the game is
  drawn smaller than 1280x720.
- **Every Mod Starts Off for New Players:** Choose your own in the game's **Settings → Mods**. If you
  already play, your mods stay the way they are.
- **Box Tabs Works Now:** This mod gives storage boxes extra pages. Before, it never turned on.

#### PKP1.4.1

- **Smoother Frame Generation:** Almost every extra frame now reaches the screen. In our test on a
  Switch V1, half of them were lost before. It is still experimental and off by default.
- **Better Upscaling:** Two new choices make a lower 3D Resolution look clearer: **SGSR 1**, with
  the sharpest edges, and **Catmull-Rom**. **Bilinear + Sharpening** now really sharpens the
  picture. [Speed and how to get them](docs/settings.md#upscaling).
- **Complete Save Editor:** **PokoHexNX (Beta)** is now in **Extras** and **Saves**. Change your bag,
  villagers, moves, upgrades, and collection, with an undo for every change. It backs up your save
  first and can put your changes into the game for you.
- **Clearer Names:** **Picture** is now **Graphics Settings**, **This App** is **App Settings**,
  **Steady Speed** is **Prioritize Performance**, and **Always Sharp** is **Prioritize Graphics**.
- **USB Mouse (Experimental):** Use a USB mouse as the game's pointer while the console is in its
  dock. Detach both Joy-Con from the console first.
- **Custom Stays Selected:** The app no longer shows another choice after you select **Custom**.
- **Three Game Bugs Fixed:** You can cook at the snowflake party cooking pot right away, you can take
  accessories off Professor Tangrowth again, and the 100,000-point photo challenge shows the right
  number in English.

</details>

<details>
<summary><b>New in PKP1.4</b></summary>

- **Rewritten for Pokopia:** The code that began as Ounce2NX is now our own, made for this one
  game. Many hidden bugs were fixed along the way.
- **New Look:** Both apps have a new design with light and dark modes. The desktop app's first
  page always shows your next step.
- **Saves Page:** Back up, restore, and delete saves on your Switch without another app.
- **Built-In Installer:** The PKP2NX app installs the title made by your desktop app, so you no
  longer need a separate installer.
- **4th CPU Core Sharing (Optional):** About 5% more frames per second on our Switch Lite and
  Switch V1, both overclocked to CPU 1224 MHz and GPU 845 MHz. Off by default.
- **Lighter Shaders (Optional):** Less work for the graphics chip with shadows turned off. Off by
  default. [What it does and why](docs/settings.md#lighter-shaders).
- **Faster Startup and Faster Shader Builds:** A Switch Lite reached the title screen in about 74
  seconds instead of 112. Shader builds took about 40% less time on a small Windows laptop.
- **Loading Screen and Skip the Title:** Choose a picture for startup, or go straight to your save.

</details>

Every change, fix, and known issue is in the [changelog](CHANGELOG.md#pkp15).

### Known Issues in PKP1.5

- **Updating From PKP1.4.4 on Windows:** PKP1.4.4 still has the old updater. If it says "the app
  did not close", select **Update Now** again. If a virus scanner holds a file, the update can stop
  halfway. Then [download the new app](../../releases/latest) and extract it over the app's folder.
- **Smaller Shader Pack:** Your Switch can keep the large pack until your next update. As long as **PKP2NX Rescue** can bring back a version from before PKP1.5, that version needs it.
- **New Mods:** They are new, so back up your save first. Please tell us what does not work.
- **Game Version 3.0.1:** Not supported yet. Stay on 3.0.0 for now.

### In Progress

- **Game Version 3.0.1:** We are preparing PKP2NX for it.
- **Performance:** We are working on a higher frame rate in busy towns.

Plans can change before release.

<a id="updating-to-pkp144"></a><a id="updating-to-pkp143"></a><a id="updating-to-pkp142"></a><a id="updating-to-pkp141"></a>
## Updating to PKP1.5

Your save, settings, and shaders are kept. Back up your save first: in the PKP2NX app, go to
**Saves → Back Up Now**.

| You Have | Do This |
|---|---|
| **PKP1.4.4** | On the Switch, open the PKP2NX app and go to **App Settings → Updates → Check for Update**. If updates are off, select **Turn Updates On / Off** first. Open the app once after the update. On the computer, open the desktop app and accept its update. |
| **PKP1.4.1 to PKP1.4.3** | The same. **On Windows, download the new desktop app** from the [release page](../../releases) and extract it to a new folder. The **Update Now** button works on Windows from PKP1.4.4 on. |
| **PKP1.4** | On the Switch, open the PKP2NX app and go to **This App → Updates**. If updates are off, select **Turn Updates On / Off** first. Then select **Check for Update**. On Mac and Linux, open the desktop app and accept its update. **On Windows, download the new desktop app** from the [release page](../../releases) and extract it to a new folder. The **Update Now** button works on Windows from PKP1.4.4 on. |
| **PKP1.3 to PKP1.3.2** | On the Switch, open the PKP2NX app and go to **System → Updates**. If updates are off, select **Turn Updates On / Off** first. Then select **Check for Update**. On Mac and Linux, open the desktop app and accept its update. **On Windows, download the new desktop app** from the [release page](../../releases) and extract it to a new folder. The **Update Now** button works on Windows from PKP1.4.4 on. |
| **PKP1.3 to PKP1.3.2, and you use Link Play** | Do the step above. Then, in the desktop app, select **Prepare Pokopia** and **Copy and Install**. On the Switch, open the PKP2NX app and select **Install**. Do this on every console you play with: a console with the old title cannot see one with the new title. |
| **PKP1.2.3 or older** | <a id="updating-to-pkp13"></a>Follow the [PKP1.3 steps](https://pkp2nx.com/install#update-13) once first. They rebuild the title so that your save can grow past 64 MiB. |
| **Game version 2.0.1a** | Update the desktop app, then copy the game to the console again. Updates on the console need game version 3.0.0. |
| **Any of these, for the smaller pack** | Start the game once on your Switch. Then, in the desktop app, select **Copy and Install**. |
| **Any of these, for all of Lighter Shaders** | In the desktop app, select **See Every Step → Shader Pack → Build Again**, then **Copy and Install**. It takes minutes with a pack from PKP1.4 or newer, and longer with an older one. |
| **New to PKP2NX** | Start with the [Quick Start](#quick-start). |

The app calls this page **App Settings** from PKP1.4.1 on, **This App** in PKP1.4, and **System**
before that.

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
   `PKP2NX-x86_64.AppImage` (Linux), or `PKP2NX-macos-arm64.zip` (Mac with Apple silicon). Notes
   for each system are below.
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

<details>
<summary><strong>Windows Notes</strong></summary>

1. Download `PKP2NX-windows-x86_64.zip` from [Releases](../../releases) and
   extract it to a simple ASCII-only path (for example `C:\PKP2NX`, avoiding
   spaces or non-ASCII characters in the path).
2. Run `bin\pkp2nx-gui.exe`. If Windows Defender SmartScreen warns about
   an unsigned app, click **More info** -> **Run anyway**.
3. Under **Connection**, use **Wi-Fi (FTP)**, a **USB Cable**, or an **SD Card Folder**.

</details>

<details>
<summary><strong>Windows Through WSL2 (Fallback)</strong></summary>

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
<summary><strong>Linux Notes</strong></summary>

Make the AppImage runnable once, then start it:

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

</details>

<details>
<summary><strong>macOS (Apple Silicon) Notes</strong></summary>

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
3. Open `PKP2NX.app`. Under **Connection**, use **Wi-Fi (FTP)** or an
   **SD Card Folder** (macOS has no built-in MTP driver for USB copying).

</details>

## Pokopia Game Guide

The website has a free player guide to Pokopia, written in our own
words and checked against several player guides:

- [Overview](https://pkp2nx.com/guide): first steps, the story areas in
  order, Palette Town, ranks, and what opens after the credits.
- [Skills](https://pkp2nx.com/guide-skills): the moves other creatures
  teach your Ditto, who teaches each one, and how to unlock it.
- [Habitats and Mosslax](https://pkp2nx.com/guide-habitats): how
  habitats work, the hard ones with drawn diagrams, waking Mosslax and its
  food boosts.
- [Crafting and Power](https://pkp2nx.com/guide-crafting): Lumber,
  Bricks, Paper, Ingots, Glass, Concrete and Tinkagears, electricity and paint,
  with diagrams of each crafting chain.
- [Food and Farming](https://pkp2nx.com/guide-food): crops, cooking
  recipes and which move each dish powers up.
- [Islands, Events, and DLC](https://pkp2nx.com/guide-islands): Dream and
  Cloud Islands, every event so far, the expansions and the game versions.

## Performance

Measured with PKP1.4 on our own consoles, handheld, with Pokopia 3.0.0. Use these numbers as a
reference point, not a promise: yours depend on your settings, your clock speeds, and where you play.

### Clock Speeds

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-clocks-dark.svg">
  <img alt="Average frame rate by clock speed. Normal clocks: Switch V1 22.2 and Switch Lite 23.8 fps. Memory at 1600 MHz only: 22.5 and 24.6. CPU at 1785 MHz only: 22.2 and 24.5. Recommended clocks: 29.4 and 28.4" src="docs/img/perf-14-clocks-light.svg">
</picture>

We recommend CPU 1224 MHz, GPU 768 MHz, and memory 1600 MHz. PKP2NX does not change clocks
above the console's normal maximum. You need a separate clock tool, and overclocking is at your
own risk.

### 4th CPU Core Sharing

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-core-dark.svg">
  <img alt="4th CPU core sharing. PKP2NX only: Switch V1 31.0 and Switch Lite 28.2 fps. Shared with the game: 32.4 and 29.8" src="docs/img/perf-14-core-light.svg">
</picture>

This optional setting raised the frame rate by about 5% on both overclocked consoles.

### Startup Time

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-14-start-dark.svg">
  <img alt="Time to start the game. First start after updating: Switch V1 118, Switch Lite 112, and Switch V2 92 seconds. Second start: 74, 74, and 60" src="docs/img/perf-14-start-light.svg">
</picture>

The tables, the cost of each graphics setting, and all older data are in the
**[performance guide](docs/performance.md)** and on the
[website](https://pkp2nx.com/performance).

<details>
<summary><strong>Older Data: Fixed-Clock Runs (December 18 to 19, 2026)</strong></summary>

Switch V1, handheld, CPU 1224 MHz, GPU held at 768 MHz, memory 1833 MHz. With frame generation
off, the game held the 30 fps limit: about 29.9 fps on average, with 96 to 97% of frames on time.
With frame generation on, it averaged 25.7 to 27.8 fps.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-runs-fps-dark.svg">
  <img alt="Average frame rate per run: runs C to F with frame generation off and clocks held at 29.9 to 30.0 fps; runs A and B with frame generation on at 27.8 and 25.7 fps" src="docs/img/perf-runs-fps-light.svg">
</picture>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/img/perf-runs-beat-dark.svg">
  <img alt="Share of frames on the 30 fps beat per run: 95.9 to 96.8% for runs C to F, 15.5% and 3.9% for runs A and B with frame generation on" src="docs/img/perf-runs-beat-light.svg">
</picture>

</details>

<details>
<summary><strong>Older Data: Survey on Both Consoles (December 16 to 17, 2026)</strong></summary>

55 sessions of normal play, about 5.8 hours, before PKP1.4.

| | Switch V1 (Erista) | Switch Lite (Mariko) |
|---|---|---|
| Average Frame Rate | **28.9 fps** | **28.7 fps** |
| Frames on Time for 30 fps (34 ms or Less) | 89.6% | 97.4% |
| Visible Hitches (Frames Over 50 ms) | 0.65% | 0.19% |
| GPU Time per Frame (of 33.3 ms at 30 fps) | 18.1 ms | 19.7 ms |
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

## Known Limits

- **Pokopia only**, updates 3.0.0 and 2.0.1a. No other game is supported; for other games, use [Ounce2NX](https://github.com/traumzip/Ounce2NX).
- **Game version 2.0.1a** has the game, Link Play, the picture settings and the
  save editor. It has no mods, no extra tabs in the game's Settings and no
  updates on the console: those need 3.0.0.
- **Tested on firmware 22.5.0**, on three consoles: a Switch V1 (Erista), a
  Switch V2 and a Switch Lite (both Mariko), all with Atmosphère 1.12.3 on
  emuMMC, in handheld and docked mode. OLED and other firmware are untested.
- **Firmware 19.0.1:** PKP1.3.2 stopped at startup on the one Switch V2 we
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
- **Computers:** Windows (64-bit), Linux, or a Mac with Apple silicon. The Mac download can arrive
  a little after the others, and nobody has reported on a real Mac yet. If the Windows app gives
  you trouble, the Linux app also runs in WSL2.
- **Save editor:** Experimental. We have used it on one Switch V2 with game version 3.0.0.
- **Console language:** Experimental and not yet tested on a console.
- **4th CPU core sharing:** Not yet tested with Link Play.
- **Consoles modified with 8 GB of memory:** Not tested. **Extra memory** is off by default.
- **You build your own title:** releases contain the tools, never the game.
  The first shader pack build takes a while and a good amount of RAM.

## FAQ

**How do I update PKP2NX?**
Open the PKP2NX app in the Homebrew Menu, then go to **App Settings → Updates** (**This App** in
PKP1.4, **System** before that). It installs signed updates without a computer. Coming from PKP1.2.3 or older, you
need the desktop app once: see [Updating to PKP1.5](#updating-to-pkp15).

<a id="rebuild-141"></a>**Do I have to rebuild the shader pack for PKP1.5?**
No. But for all of **Lighter Shaders**, add the new shaders once: in the desktop app, open **See Every
Step → Shader Pack** and select **Build Again**, then go back to the first page and select **Copy and
Install**. If your pack is from PKP1.4 or newer, that takes minutes. An older pack takes longer. If you
last built it before PKP1.4.1, this also adds **SGSR 1** and **Catmull-Rom**, and **Bilinear +
Sharpening**, the default, then really sharpens the picture below 1280x720.

**My save failed with "not enough free storage space".**
That is the 64 MiB limit from before PKP1.3 ([#5](../../issues/5)). Back up with JKSV, then follow
the [PKP1.3 steps](https://pkp2nx.com/install#update-13).

**An update made things worse. How do I go back?**
**App Settings → Updates → Undo Last Update** puts the previous files back, until you select **Keep
This Update**. If the app does not start at all, open the separate **PKP2NX Rescue** app in the
Homebrew Menu.

**The game shows a black screen and goes back to the HOME menu.**
The Switch tells you when game files on the SD card are missing: select **Copy and Install** in the
desktop app again. If the screen just stays black, the console has no shader pack yet: select
**Prepare Pokopia**, then copy again.

**The game's clock or an event starts hours off.**
Set the **Time zone** row in the Mods menu's Time tab to your console's time
zone (game version 3.0.0).

**Does it run docked? On an OLED?**
**Docked:** Yes. **OLED:** It should run like the Switch V2, which has the same chip and memory, but we
have not tried one. We test on a Switch V1, a Switch V2, and a Switch Lite.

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
- [docs/phone-app.md](docs/phone-app.md): build the shader pack on an Android phone (beta)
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

## Building From Source

<details>
<summary><strong>How to Build PKP2NX Yourself</strong></summary>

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
