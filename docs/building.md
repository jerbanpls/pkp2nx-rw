# Building

## Prerequisites

- Linux x86-64.
- [devkitPro](https://devkitpro.org/) (at `/opt/devkitpro` or `~/devkitpro`)
  with devkitA64, libnx, deko3d, uam, switch-glm and switch-tools. Install
  `dkp-pacman` as devkitPro's Getting Started page says, then:
  `sudo dkp-pacman -S devkitA64 libnx deko3d uam switch-glm switch-tools`
- `make`, `git`, `patch`, `curl`, `sha256sum`, `python3` (with `venv`), a C
  and C++ compiler, `cmake` and `ninja`.
- For the shader tools: `meson`, `bison`, `flex`, Python's `mako` module and
  the .NET 10 SDK.
- For the desktop app: a C++17 compiler and SDL2 with its development files.
- On Ubuntu or Debian, all host packages in one line (the .NET 10 SDK is a
  separate install from Microsoft):
  `sudo apt-get install -y git make curl patch cmake ninja-build g++ meson bison flex python3-mako python3-venv pkg-config libsdl2-dev libgl1-mesa-dev libegl1-mesa-dev libwayland-dev libxkbcommon-dev libx11-dev`
- For `make game`: your own console's keyset.

## First setup

```bash
./scripts/bootstrap.sh
source scripts/env.sh
```

Install the shader tools' prerequisites (meson, ninja, bison, flex, mako,
the .NET 10 SDK) before running it. `bootstrap.sh` checks the toolchain,
writes `.env` from `.env.example`, builds hacBrewPack, fetches borealis into
`external/`, builds Ounce2NX's uam (`scripts/build-shader-tools.sh
--uam-only`), then builds `build/pkp2nx-game.nso` and `build/PKP2NX.nro`
(`make app`). Without that uam the runtime is built with its upscalers off.
Then edit `.env`:

| Variable | Meaning |
|---|---|
| `O2N_KEYS` | your keyset (default `~/.switch/prod.keys`) |
| `O2N_VIA` | how `sdftp.py` reaches the SD card: `ftp` (default), `usb` or a card folder |
| `O2N_FTP_HOST`, `O2N_FTP_PORT`, `O2N_FTP_USER`, `O2N_FTP_PASS` | the console's FTP server |
| `O2N_OUTPUT` | a folder for titles and shader packs, outside the checkout |

## Build targets

| Command | Result |
|---|---|
| `make` | `build/pkp2nx-game.nso` (the runtime) and `build/PKP2NX.nro` (the settings app). Run `./scripts/build-shader-tools.sh --uam-only` (or `bootstrap.sh`) first, or the runtime is built with its upscalers off. The runtime's log names it by its build ID, so titles need building again only when its code changed |
| `make shader-tools` | uam with Ounce2NX's patch, the shader translator and the extractor's Python, under `external/` |
| `make gui` | the desktop app, `build/gui/pkp2nx-gui` (`.exe` on Windows); run `make` first so it has a runtime to put in titles |
| `make game PROFILE=games/<folder>` | one game's title, `build/games/<Name>.nsp` |
| `make check-cave` | checks that a profile's cave code (`games/*/asm`) matches its patch files |
| `make check-public` | checks the tree for keys, game files and local paths |
| `make clean` | removes build output |

Downloads, all into `external/`: borealis and hacBrewPack at fixed commits,
Mbed TLS 2.16.12, portable-file-dialogs and the IBM Plex fonts (checked
against their hashes), the uam source, the translator's NuGet packages, and
the Python packages in `tools/shaders/requirements.txt`. No game data, keys
or firmware.

## Release builds

```bash
./scripts/fetch-borealis.sh
./scripts/build-shader-tools.sh --uam-only
make app
./scripts/build-hacbrewpack.sh
O2N_XLATE_SELF_CONTAINED=1 ./scripts/build-shader-tools.sh
mkdir -p external/bin && cp "$DEVKITPRO/tools/bin/npdmtool" "$DEVKITPRO/tools/bin/nacptool" external/bin/
python3 scripts/build-toolkit.py --out dist
scripts/build-appimage.sh --toolkit dist --out out
scripts/test-appimage.sh out/PKP2NX-x86_64.AppImage
```

`build-toolkit.py` packs the prebuilt tools, `build-appimage.sh` the
AppImage, and `test-appimage.sh` checks it with no tools on the PATH.
`build-appimage.sh` also needs `mksquashfs` and the development files SDL2
needs for X11, Wayland and OpenGL (its header lists them).

A release must be built on a system as old as Ubuntu 22.04: newer glibc
versions are refused. The release workflow does this on GitHub Actions
([gui.md](gui.md#prebuilt-tools)). For a local test on a newer system, add
`--allow-libs` to `build-toolkit.py` and `build-appimage.sh`.

Release builds need a git checkout (a clone, not a downloaded archive):
the toolkit and the AppImage are made for the commit checked out. Without
a GitHub `origin` remote, set `O2N_APPIMAGE_REPO=<owner>/<repo>` first: the
AppImage records it as the repository its source comes from.

## Troubleshooting

| Problem | Fix |
|---|---|
| `Please set DEVKITPRO` | `source scripts/env.sh` |
| deko3d or uam not found | install the devkitPro packages `deko3d` and `uam` |
| `glm/vec2.hpp: No such file or directory` | install the devkitPro package `switch-glm` (a glm installed for the host does not reach the Switch compiler) |
| `make game` says keys are missing | set `O2N_KEYS` to your keyset |
| the log says the runtime was "built without Ounce2NX's uam" | run `./scripts/build-shader-tools.sh --uam-only`, then `make` again |
| `dotnet: command not found` | install the .NET 10 SDK (only shader packs need it) |
| `hacbrewpack not found` | run `scripts/build-hacbrewpack.sh` |
| The install stays at "checking" | the console lacks signature patches |
| "No game files for this title" | copy the game (`sdftp.py push-game`) |
