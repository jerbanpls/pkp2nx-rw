# Building

You need a PC with Linux (x86-64; WSL2 works, too), some time for the first
setup, and, for a title, the keyset of your own console.

## Prerequisites

**devkitPro**, the compiler and libraries for the Switch, in `/opt/devkitpro` or
`~/devkitpro`. Its [Getting Started page](https://devkitpro.org/) explains how
to get `dkp-pacman`. Then:

```bash
sudo dkp-pacman -S devkitA64 libnx deko3d uam switch-glm switch-libzstd switch-tools
```

**Packages of your Linux distribution.** On Ubuntu and Debian this is all of them:

```bash
sudo apt-get install -y \
    bison cmake curl flex g++ git make meson ninja-build patch pkg-config python3-mako python3-venv \
    libegl1-mesa-dev libgl1-mesa-dev libsdl2-dev libwayland-dev libx11-dev libxkbcommon-dev
```

Elsewhere the names differ a little. What each is for:

| For | Needed |
|---|---|
| everything | `git`, `make`, `cmake`, `ninja`, `patch`, `curl`, `sha256sum`, a C and a C++ compiler, `python3` with `venv` |
| the settings app | `bison`, `flex`, and Python's `mako`, for the shader compiler in it |
| the shader tools | the same, `meson`, and the .NET 10 SDK, which comes from Microsoft |
| the desktop app | a compiler that knows C++17, and SDL2 with its headers |

## First setup

```bash
./scripts/bootstrap.sh
source scripts/env.sh
```

`bootstrap.sh` tells you what is missing. If nothing is, it downloads borealis,
builds hacBrewPack, our uam, the runtime and the settings app, and creates a
file `.env` for your own settings. Have the shader tools' programs installed
by then: without our uam the runtime still builds, but cannot upscale.

`env.sh` is for one shell. Run it again in each new one.

In `.env`:

| Setting | Is |
|---|---|
| `O2N_KEYS` | the file with your keyset; normally `~/.switch/prod.keys` |
| `O2N_OUTPUT` | where titles and shader packs go. Choose a folder outside the checkout |
| `O2N_VIA` | how to get to the SD card: `ftp`, `usb`, or the folder where it is mounted. `ftp` if not set |
| `O2N_FTP_HOST`, `O2N_FTP_PORT`, `O2N_FTP_USER`, `O2N_FTP_PASS` | the console's FTP app |

## What you can build

| Command | Makes |
|---|---|
| `make` | the runtime `build/pkp2nx-game.nso`, and `build/PKP2NX.nro`, the settings app |
| `make fast-dev` | the two Switch programs in about half the time, less optimized, in `build/fast-dev/`. To see whether a change compiles, not for a console you play on |
| `make fast-dev-gui` | the same for the desktop app: `build/gui-fast-dev/pkp2nx-gui` |
| `make shader-tools` | what a shader pack is built with, in `external/`: our uam, the translator, a Python for the extractor |
| `make gui` | the desktop app: `build/gui/pkp2nx-gui`, on Windows with `.exe`. It takes the runtime from `build/`, so `make` comes first |
| `make game PROFILE=games/<folder>` | the title of one game, `build/games/<Name>.nsp` |
| `make check-public` | nothing. It looks for what must not be published: keys, game files, paths from your computer |
| `make check-cave` | nothing. It checks whether the patch files made from `games/*/asm` are up to date |
| `make clean` | free space: everything built is deleted |

A runtime is known by its build ID, which is in its log. It changes only when
the code does. If it is still the same after `make`, your titles are still good.

**On a small PC** nothing has to be set: the builds run as many compilers at once
as the processor has threads and the free memory has room for. `O2N_JOBS=1 make`
decides otherwise. Install `ccache` if you build often (`sudo apt-get install
ccache`): it is used by itself, and what was compiled before then takes seconds,
even after `make clean`. [BUILD_OPT_LOG.md](../BUILD_OPT_LOG.md) has the numbers.

The scripts put what they download into `external/`, always the same versions:
borealis, hacBrewPack, uam, what makes the frame generation files, Mbed TLS
2.16.12, portable-file-dialogs, the IBM Plex fonts, .NET packages for the translator, and the Python packages named in
`tools/shaders/requirements.txt`. None of it is from a game or a console.

## Release builds

GitHub builds the releases ([gui.md](gui.md#prebuilt-tools)). To do on your own
computer what it does for Linux:

```bash
./scripts/fetch-borealis.sh
./scripts/fetch-lsfg-prep.sh
./scripts/build-shader-tools.sh --uam-only
make app
./scripts/build-hacbrewpack.sh
./scripts/build-lsfg-verify.sh
./scripts/build-lsfg-prep.sh
O2N_XLATE_SELF_CONTAINED=1 ./scripts/build-shader-tools.sh
python3 -I scripts/build-toolkit.py --out dist
./scripts/build-appimage.sh --toolkit dist --out out
./scripts/test-appimage.sh out/PKP2NX-x86_64.AppImage
```

The last three pack the tools, make the AppImage, and try it as somebody would
who has none of this installed. The AppImage needs two more things:
`mksquashfs`, and the headers for SDL2 on X11, Wayland and OpenGL; all their
packages are in `.github/workflows/release.yml`.

- **Use Ubuntu 22.04 or something equally old.** What is built on a newer Linux does
  not start on an older one, so the scripts refuse it. If it is only for you,
  give `build-toolkit.py` and `build-appimage.sh` the option `--allow-libs`.
- **Use a clone**, not a downloaded archive. The source that goes into the
  AppImage is that of the commit you are on.
- The AppImage remembers its repository on GitHub, by `origin`. If yours is
  elsewhere, name one: `O2N_APPIMAGE_REPO=<owner>/<repo>`.

## The phone app

`android/` is an app for Android 11 and newer on 64-bit ARM phones. It builds the
shader pack from the player's own dump, with the same engine as the desktop app.
First what it brings along, then the app itself:

```bash
ANDROID_NDK_HOME=<the NDK, r27 or newer> ./scripts/build-phone-tools.sh
ANDROID_HOME=<the Android SDK> gradle -p android :app:testDebugUnitTest :app:lintDebug :app:assembleDebug
```

This needs Java 17 or newer and Gradle 9.7.1. The app is then in
`android/app/build/outputs/apk/debug/`.

The first script leaves in `external/phone/out/` the compiler, the translator and
Python, named like libraries because Android starts no other programs of an app,
and an archive with the engine as git has it at `HEAD`. **Commit before you run
it**, or your changes to the engine are not in the app.

What the app does with them:

1. It unpacks the archive into its own storage, again for each version of the
   app, and keeps `games/*/local.ini`.
2. For each line of `external/phone-programs` it makes a link at the first path
   to the program named second. The programs' folder changes with every update of
   the app, so it makes the links at each start.
3. It copies the dump, without the movies, from the picked folder to its own
   storage: the tools read files, and Android gives an app only streams of a
   picked folder.
4. It runs `tools/engine/o2n_engine.py` and reads the answers as the desktop app
   does: `dump-root`, `shaders`, `job-watch`, `job-stop`. A finished pack that
   only lacks replacements of a newer version gets those alone.

`adb shell run-as com.pkp2nx.app cat files/build.log` shows its log, if the app
is a debug build.

## If something is missing

| What you see | What helps |
|---|---|
| `Please set DEVKITPRO` | `source scripts/env.sh` in this shell |
| `deko3d not found`, `uam not found` | devkitPro's packages with these names |
| `glm/vec2.hpp: No such file or directory` | devkitPro's package `switch-glm`. The one of your Linux is not for the Switch |
| `dotnet: command not found` | the .NET 10 SDK. Only shader packs need it |
| "built without Ounce2NX's uam" in a game's log | `./scripts/build-shader-tools.sh --uam-only`, and then `make` |
| `hacbrewpack not found` | `./scripts/build-hacbrewpack.sh` |
| `make game` cannot find your keys | the right path for `O2N_KEYS` in `.env` |
| the installer does not get past "checking" | signature patches on the console |
| "The game's files are not on the SD card" on the console | the game is not on the card yet: Copy to the console, or `sdftp.py push-game` |
