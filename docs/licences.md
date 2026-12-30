# Licenses

PKP2NX is free software under the GPL, version 3 or later: [LICENSE](../LICENSE).
It began as a copy of [Ounce2NX](https://github.com/traumzip/Ounce2NX) by traumzip and
everyone who sent code there, and has been written anew since. Its MIT license is
kept here, and comes with every download: [Ounce2NX.txt](../third_party/licenses/Ounce2NX.txt).

What you download is more than our own code. This page says whose work is in
it. The licenses themselves are in every download, in a folder with a
`README.txt` that lists them:

| Download | Folder |
|---|---|
| the settings app, `PKP2NX.nro` | `romfs:/licenses/`, inside the file |
| the desktop app | `resources/licenses/`, next to the program |
| the AppImage | `usr/bin/resources/licenses/`, inside the file |
| the toolkit | `build/licenses/`, in the zip |

`scripts/collect-licenses.py` puts them there, following the list in
`scripts/licences.ini`. Most texts come with the source of the part they are
for. The others are kept in [`third_party/licenses/`](../third_party/licenses/README.md).

## Who made what

**The runtime**, which is in every title:

- libnx (ISC), newlib (BSD and similar), libgcc (GPL with the GCC Runtime
  Library Exception)
- deko3d (zlib), for the graphics
- Zstandard (BSD-3-Clause), to unpack shaders
- libvpx (BSD-3-Clause), for movies, with nxnative's decoder protocol (MIT)
- AMD's FSR 1 shaders (MIT)
- Qualcomm's Snapdragon Game Super Resolution 1 shader (BSD-3-Clause)
- lsfg-deko3d (GPL-3.0-or-later; its build files GPL-2.0-or-later), for frame
  generation. PalindromicBreadLoaf made it from Dolphin-NX's; ours is a
  copy from NetherSX2_nx (`third_party/lsfg-deko3d/SOURCE.txt` lists our
  changes), of which the runtime has the parts that work on the console. The shaders it
  needs are **not** in any download. You make them from your own
  `Lossless.dll` with the desktop app or the settings app

**The settings app**:

- libnx, newlib, deko3d as above, and libstdc++
- borealis (Apache-2.0) and what it brings: nanovg, yoga, {fmt}, tweeny,
  TinyXML-2, GLM, stb and others
- [Monocypher 4.0.3](../third_party/monocypher/LICENCE.md) with its Ed25519
  (BSD-2-Clause), to check the signature of updates

**The desktop app**: borealis again, stb (MIT or public domain),
portable-file-dialogs (WTFPL), and the typeface IBM Plex (OFL-1.1). The AppImage
also has

- SDL2 (zlib)
- Python 3.12 (PSF-2.0) and its libraries, with lz4 and backports.zstd
- the AppImage runtime (MIT), and in it libfuse (LGPL-2.1)

**The toolkit**:

- hacBrewPack (GPL-2.0) with Mbed TLS 2.16.12
- npdmtool and nacptool (ISC)
- uam (zlib) with code from Mesa (MIT)
- o2n-lsfg-prep, which makes the frame generation files from your own
  `Lossless.dll`: lsfg-deko3d (GPL-3.0-or-later) and `tools/lsfg` (parts of it
  GPL-2.0-or-later), with SPIRV-Cross (Apache-2.0), PalindromicBreadLoaf's
  version of uam (fincs' license, like zlib's, and MIT for what is from Mesa),
  DXVK's shader translator (zlib) as Bloodframe has it, and the Vulkan headers
  (Apache-2.0 or MIT)
- the shader translator, made of Ryujinx's shader library and additions from
  nxnative (both MIT), with the .NET runtime (MIT)
- on Windows FFmpeg (LGPL-3.0), as others built it. `FFmpeg-LGPL-3.0.txt` has
  the license; `FFmpeg-Windows-sources.txt` says for each library in it where
  the source is

**The phone app** (`android/`): uam and the shader translator as above, python.org's
Python 3.14 for Android (PSF-2.0) with the libraries built into it, lz4 for
Python (BSD-3-Clause, BSD-2-Clause), and AndroidX with Kotlin (Apache-2.0). The
texts are in the app, under **Licenses**.

The server for Cloud Islands, `pkp2nx-cloud-server`, is in none of them. It is
made from `Raikaru/pokopia-cloud-server`, has a repository of its own
(GPL-3.0-or-later), and PKP2NX talks to it only over your network.

## Where the source is

- of PKP2NX: here, and complete as `source.zip` in the AppImage
- of hacBrewPack: `hacbrewpack-source-<commit>.zip`, a file of each release that
  the AppImage has as well. Mbed TLS and the script that builds it are in it
- of o2n-lsfg-prep: here, and for the parts of others at the addresses and
  commits in `scripts/fetch-lsfg-prep.sh`, which fetches them. The settings app has
  the same parts
- of the AppImage runtime and libfuse: `usr/share/ounce2nx/source/` in the
  AppImage

## Where two licenses had to fit

- Apache-2.0 code may be used in a program under the GPL-3.0, so borealis is
  no problem. One file of it, the notification manager, is under the GPL-3.0
  itself; both apps use our own in its place (`src/borealis_notify/`,
  GPL-3.0-or-later).
- Apache-2.0 code may not be used in a program under the GPL-2.0. hacBrewPack
  is one, and comes with an Mbed TLS under the Apache-2.0. We build it with
  2.16.12, which one may also use under the GPL-2.0-or-later.
- Berkeley DB and Tcl/Tk come with Python, but nothing here needs them: `dbm`,
  `tkinter` and IDLE are taken out.
