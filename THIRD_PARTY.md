# Third-party code

See [the build licence list](docs/licences.md) and the notices collected by
`scripts/collect-licenses.py` for existing dependencies.

[Monocypher 4.0.3](https://monocypher.org/download/monocypher-4.0.3.tar.gz)
is used under the [BSD-2-Clause option](third_party/monocypher/LICENCE.md).
The unmodified subset in `third_party/monocypher` contains the core and
optional Ed25519 C sources and headers. The upstream licence is included.

Upstream archive SHA-512
`40904ada5c7ee4f7741733e38b69a30a4b0561cbffba5ffe7c2dce16136d540251ec0d9056ff606510d3b5b708fb8a40db7e0870d4a0b2dc17ba2bfb880f8965`.

Public CA root certificates in `src/settings/update_roots.h` (ISRG Root X1
and X2 from Internet Security Research Group; USERTrust ECC and RSA, and
Sectigo Public Server Authentication Root E46 and R46, from Sectigo). They are
published trust anchors, not code, embedded so the Switch updater can check
GitHub's release hosts. `scripts/gen-update-roots.py` copies them from the
system trust store and refuses any whose pinned SHA-256 differs.

## Experimental frame generation

[lsfg-deko3d](third_party/lsfg-deko3d/SOURCE.txt) is from NetherSX2_nx
at commit 7538df52. Its [GPL-3.0-or-later licence](third_party/lsfg-deko3d/LICENSE.md)
and individual file notices apply. The build scripts and UAM integration
carry their own notices. Users prepare shaders locally from their own
licensed copy of Lossless Scaling. No DLL or generated shaders ship here.

## Save editor (PokoHexNX)

The save editor in the settings app (`src/save_editor`) translates the save
structures and the game-table reader of [PokoHex](https://github.com/berichan/PokoHex)
by berichan (commit 2de36512) from C# to C++. PokoHex is
[GPL-3.0](third_party/licenses/PokoHex-GPLv3.txt); the translated files name
their PokoHex source. None of PokoHex's resources (item, villager and other
tables, sprites) are used or shipped: the settings app builds the tables it
shows on the console from the user's own game files. It edits copies of
JKSV backups only. zlib (devkitPro's switch-zlib, Zlib licence) does the
compression.

