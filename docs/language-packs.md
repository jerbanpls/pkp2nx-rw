# Language packs

PKP2NX can use a community language pack: a fan translation that replaces
some of the game's own files. PKP2NX ships no translations and no game
files. You must own the game and supply your own dump. A pack comes from its
own authors, under their terms.

> [!WARNING]
> **Not tested by PKP2NX.** The language pack support was written for
> PKP1.3.2 and has not been tested on a console by the PKP2NX developers.
> Players test it. Please report what works and what does not in the
> [issues](../../../issues) or on Discord, with your log.

## How it works

A pack is a folder of whole game files, laid out as in the game's `romfs`
folder (the layout emulator RomFS mods use). When the game starts, each file
in the pack that the game also has is used in place of the game's own. Your
own game files on the SD card are never changed. Remove the pack folder and
the game is back to its own text.

A pack replaces the text of one of the game's languages (usually English).
Set the game to that language in the game's own settings.

## Install a pack

1. Back up your save with **JKSV**.
2. Download the pack from its author. It must be made for **your game
   version** (PKP2NX's normal build is game 3.0.0).
3. In the pack, find its `romfs` folder.
4. Copy the **contents** of that `romfs` folder to
   `/switch/pkp2nx/games/pokopia/langpack/` on the SD card (by FTP, USB or
   with the card in your PC). Copying the `romfs` folder itself into
   `langpack/` works too.
5. Open the PKP2NX app, the game's settings, **Details**: the
   **Language pack** line says how many files will be used, or why the pack
   is not used.
6. Start the game and set its language to the one the pack replaces.

Only one pack at a time: the `langpack` folder holds one.

## When a pack is not used

The game starts with its own files and the log says why:

- **Made for another game version.** The pack's archive index (a file
  ending in `.IDX`) has another size than your game's. A pack for game
  2.0.1 does not work on 3.0.0, and the other way around.
- **No file the game has.** The files are not laid out as in the `romfs`
  folder: copy the contents of the pack's `romfs` folder.
- **An unfinished copy.** An archive's index (`.IDX`) or its data (`.BIN`) is
  missing or cut short. Copy the pack again.
- **An empty file** or **more than 64 files** in the pack.

Files in the pack that the game does not have are left out. Emulator-only
parts of a pack (code patches, `exefs` files) are not used.

## Known packs

These are community projects, not part of PKP2NX. Check each one's page for
its game version and terms.

| Language | Project | Game version |
|---|---|---|
| Portuguese (Brazil) | [LucianoNeo/pokemon-pokopia-pt-br](https://github.com/LucianoNeo/pokemon-pokopia-pt-br) | 3.0.0 |
| Portuguese (Portugal) | [kytystudio/pokemon-pokopia-pt-pt](https://github.com/kytystudio/pokemon-pokopia-pt-pt) | 2.0.1 |
| Arabic | [esa14529-alt/Pokopia-Arabic](https://github.com/esa14529-alt/Pokopia-Arabic) | see its page |

The Latin American Spanish pack
([Takeitslowww/pokopia-es-latam](https://github.com/Takeitslowww/pokopia-es-latam))
works in another way (patch records added as a tenth language), which PKP2NX
does not support yet.

## For pack authors

The runtime code is `src/runtime/romfs_list.c` (`romfs_list_langpack`). A file is
replaced whole and may have any size. An archive's index and its data
(`LI_<name>.IDX` with `LD_<name>.BIN`, `LINKDATA.IDX` with `LINKDATA.BIN`) go
together, unless only the data changes and keeps its size. Up to 64 files.
