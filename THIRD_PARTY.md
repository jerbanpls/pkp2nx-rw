# Third-party code

See [the build license list](docs/licences.md) and the notices collected by
`scripts/collect-licenses.py` for existing dependencies.

[Monocypher 4.0.3](https://monocypher.org/download/monocypher-4.0.3.tar.gz)
is used under the [BSD-2-Clause option](third_party/monocypher/LICENCE.md).
The unmodified subset in `third_party/monocypher` contains the core and
optional Ed25519 C sources and headers. The upstream license is included.

Upstream archive SHA-512
`40904ada5c7ee4f7741733e38b69a30a4b0561cbffba5ffe7c2dce16136d540251ec0d9056ff606510d3b5b708fb8a40db7e0870d4a0b2dc17ba2bfb880f8965`.

[Snapdragon Game Super Resolution 1](https://github.com/SnapdragonStudios/snapdragon-gsr)
(BSD-3-Clause, commit d926f074bcb9d714e179f1ce0fcb9ee2eeb5074e) is ported to
desktop GLSL in `games/pokopia/custom_shaders/6d2f81c04be7a935.glsl`. Its
license is in `third_party/sgsr/LICENSE`.

The Windows toolkit carries an unmodified prebuilt FFmpeg (LGPL-3.0, from
[BtbN's FFmpeg-Builds](https://github.com/BtbN/FFmpeg-Builds/releases/tag/autobuild-2026-11-30-12-45),
`ffmpeg-n9.1-7-gb19b76de55-win64-lgpl-shared-9.1.zip`, SHA-256
`6a8af335105d39a89a4314b03d913e5e2d37a54301ba3c88e9d4a02b04fdced7`) in
`external/bin/ffmpeg/`, used only to re-encode a game's movies.
`scripts/o2n_ffmpeg_win.py` pins it. Its license text and the source and
commit of every library its build recipe holds are in
`third_party/licenses/FFmpeg-LGPL-3.0.txt` and
`third_party/licenses/FFmpeg-Windows-sources.txt`, and in each Windows
build's license folder.

The phone app carries an unmodified part of python.org's Python 3.14.10 for
Android (PSF-2.0) and lz4 for Python 4.4.5 (BSD-3-Clause; the LZ4 library
BSD-2-Clause). `scripts/build-phone-python.sh` pins both archives by SHA-256.

Public CA root certificates in `src/settings/update_roots.h` (ISRG Root X1
and X2 from Internet Security Research Group; USERTrust ECC and RSA, and
Sectigo Public Server Authentication Root E46 and R46, from Sectigo). They are
published trust anchors, not code, embedded so the Switch updater can check
GitHub's release hosts. `scripts/gen-update-roots.py` copies them from the
system trust store and refuses any whose pinned SHA-256 differs.

## Link Play support (ldn_mitm)

[ldn_mitm](https://github.com/spacemeowx2/ldn_mitm) by spacemeowx2 and
contributors ([GPL-2.0](third_party/ldn_mitm/LICENSE)) makes Link Play work over
a home network. `third_party/ldn_mitm/sdcard.zip` is the author's own nightly
build of 2026-12-27, unmodified. The settings app carries the program from it and
copies it to the SD card when the player selects Install. It is a separate
program that runs beside PKP2NX.
[SOURCE.txt](third_party/ldn_mitm/SOURCE.txt) names the exact build and its
checksums, and the matching source code is in `third_party/ldn_mitm/source`.

## Experimental frame generation

[lsfg-deko3d](third_party/lsfg-deko3d/SOURCE.txt) is from NetherSX2_nx
at commit 7538df52. Its [GPL-3.0-or-later license](third_party/lsfg-deko3d/LICENSE.md)
and individual file notices apply. The build scripts and UAM integration
carry their own notices. The desktop app's program for it, `o2n-lsfg-prep`,
and the settings app on the Switch also contain [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross)
(Apache-2.0), PalindromicBreadLoaf's version of
[uam](https://github.com/PalindromicBreadLoaf/uam) (fincs' zlib-style license;
Mesa parts MIT), the shader translator of
[DXVK](https://github.com/doitsujin/dxvk) (zlib) as Bloodframe has it, with the
change in `tools/lsfg/dxbc.patch`, and the
[Vulkan headers](https://github.com/KhronosGroup/Vulkan-Headers) (Apache-2.0 or
MIT). Their license texts are in each download. Users prepare shaders locally
from their own licensed copy of Lossless Scaling. No DLL or generated shaders
ship here.

## Save editor (PokoHexNX)

The save editor in the settings app (`src/save_editor`) translates the save
structures and the game-table reader of [PokoHex](https://github.com/berichan/PokoHex)
by berichan (commit 2de36512) from C# to C++. PokoHex is
[GPL-3.0](third_party/licenses/PokoHex-GPLv3.txt); the translated files name
their PokoHex source. None of PokoHex's resources (item, villager and other
tables, sprites) are used or shipped: the settings app builds the tables it
shows on the console from the user's own game files. It edits copies of
JKSV backups only. Where 3.0.0 saves keep the Photo Ops comes from
[Pokopia-Editor](https://github.com/cycalo/Pokopia-Editor) by cycalo (GPL-3.0);
none of its code or data is here. zlib (devkitPro's switch-zlib, Zlib license) does the
compression.

