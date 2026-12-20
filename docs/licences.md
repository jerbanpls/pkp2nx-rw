# Licences

PKP2NX (`pkp2nx-rw`) is GPL-3.0-or-later ([LICENSE](../LICENSE)), based on
[Ounce2NX](https://github.com/traumzip/Ounce2NX) (MIT,
[LICENSE.Ounce2NX](../LICENSE.Ounce2NX)). Its builds contain parts made by
others, under their own licences. The optional companion Cloud Islands backend
(`pkp2nx-cloud-server`, derived from `Raikaru/pokopia-cloud-server`) lives in
a separate GPL-3.0-or-later repository and communicates only over LAN sockets.

## Where the texts are

Every build carries the licence texts of what it contains, with a
`README.txt` index (made by `scripts/collect-licenses.py`):

| Build | Licence texts |
|---|---|
| The settings app (`PKP2NX.nro`) | `romfs:/licenses/` inside the NRO |
| The desktop app | `resources/licenses/` beside the program |
| The prebuilt tools | `build/licenses/` in the toolkit zip |
| The AppImage | `usr/bin/resources/licenses/` inside it |

Texts that no fetched source carries as a file of its own are in
[`third_party/licenses/`](../third_party/licenses/README.md).

## What the builds contain

- The runtime: libnx (ISC), newlib (BSD-style), deko3d (zlib), libgcc (GCC
  Runtime Library Exception), libvpx (BSD-3-Clause), the FSR 1 shaders (MIT)
  and nxnative's decoder protocol (MIT).
- The settings app: [Monocypher 4.0.3](../third_party/monocypher/LICENCE.md)
  (core and optional Ed25519, BSD-2-Clause), libnx, newlib, deko3d, libstdc++ and borealis
  (Apache-2.0) with the libraries it carries (nanovg, yoga, {fmt}, tweeny,
  TinyXML-2, GLM, stb and others).
- The desktop app: borealis, portable-file-dialogs (WTFPL), IBM Plex
  (OFL-1.1) and stb (MIT or public domain).
- The tools: hacBrewPack (GPL-2.0) with Mbed TLS 2.16.12, npdmtool and
  nacptool (ISC), uam (zlib) with Mesa code (MIT), and the shader translator
  (Ryujinx's library and nxnative's additions, MIT) with the .NET runtime
  (MIT).
- The Windows tools also carry an unmodified prebuilt FFmpeg (LGPL-3.0) for
  the movie step, with the libraries its build recipe holds; the texts and
  the source of each library are in `FFmpeg-LGPL-3.0.txt` and
  `FFmpeg-Windows-sources.txt`.
- The AppImage adds SDL2 (zlib), Python 3.12 (PSF-2.0) with its libraries,
  lz4, backports.zstd, and the AppImage runtime (MIT) with libfuse
  (LGPL-2.1).

- Runtime (frame generation): `third_party/lsfg-deko3d` (GPL-3.0-or-later,
  by PalindromicBreadLoaf, adapted from Dolphin-NX; build files
  GPL-2.0-or-later), copied unchanged from NetherSX2_nx
  (`third_party/lsfg-deko3d/SOURCE.txt`). Its run-time parts are compiled into
  the runtime. The shaders are prepared on the user's PC by `tools/lsfg`
  (its uam glue GPL-2.0-or-later), which fetches uam (PalindromicBreadLoaf's
  fork; fincs' zlib-style licence, Mesa parts MIT) and SPIRV-Cross
  (Apache-2.0). Nothing of Lossless Scaling ships: the user prepares the
  shaders from their own `Lossless.dll`.

## Source that goes with them

- hacBrewPack (GPL-2.0): `hacbrewpack-source-<commit>.zip` in each release
  and in the AppImage, with the Mbed TLS archive and the build script.
- libfuse (LGPL-2.1): its source and the AppImage runtime's are in the
  AppImage, under `usr/share/ounce2nx/source/`.
- PKP2NX (`pkp2nx-rw`) itself: GPL-3.0-or-later ([LICENSE](../LICENSE));
  upstream Ounce2NX portions carry MIT ([LICENSE.Ounce2NX](../LICENSE.Ounce2NX));
  the AppImage carries the full repository source as `source.zip`.

## Choices made

- borealis is Apache-2.0, which is compatible with PKP2NX's GPL-3.0-or-later.
  borealis's own notification manager is GPL-3.0; both apps still use
  `src/borealis_notify/` (MIT).
- hacBrewPack is GPL-2.0, which the Apache-2.0 Mbed TLS in its checkout
  cannot be combined with. It is built against Mbed TLS 2.16.12 instead,
  used under the GPL-2.0-or-later.
- The AppImage's Python has no `dbm`, `tkinter` or IDLE.
