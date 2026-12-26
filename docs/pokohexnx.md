# PokoHexNX name tables

The save editor in PKP2NX Settings (PokoHexNX, a translation of PokoHex by
berichan, GPL-3.0) shows item, Pokedex, habitat, move, reaction, photo and
villager names, and needs a few of the game's parameter tables. None of them ships
with PKP2NX. The console builds them from the game files you already copied
to the SD card, the first time the editor opens, and keeps the result on
your card.

## Where it comes from

- The game folder: `/switch/pkp2nx/games/<folder>/`. The RomFS is the one
  dump discovery picks (`updates/<version>/romfs`, then `base/romfs`, then
  `romfs`), loose or packed (`romfs.o2n-pack`).
- Read: `LI_C0_R.IDX` and `LD_C0_R.BIN` (the game's LINKDATA archive).
- Written: `/switch/pkp2nx/games/<folder>/pokohex/pokohex.pack`, under a
  temporary name first, then renamed.

It is built again when the archive's index, its data size, the language or
the builder's format version change (the pack stores that key). Deleting the
`pokohex` folder is always safe: the next start of the editor builds it.

## Game versions

The archive's entry count tells the game version apart.

| Entries | Game | Tables |
|---|---|---|
| 11783 | 1.0.4 | item names |
| 12298 | 2.0.1 | everything (PokoHex's numbers) |
| 12897 | 3.0.0 | names, catalog and item paint; map moves not yet known (off) |

Any other count is refused with its number in the message; table numbers are
never guessed. The 3.0.0 numbers were found by table shape in a 3.0.0 dump and
checked against known item, move and Pokedex names.

## Pack format (version 3)

Little endian. `"PKHXTBL1"`, u32 format version, u32 entry count of the
archive, then sections until `END.`: a 4-byte tag, a u32 body size, the body.
A table the version does not have is left out.

| Tag | Body |
|---|---|
| `KEY ` | the build key (text) |
| `LANG` | the language code (`jp en fr it de es zht ko zhs`) |
| `ITEM` | strings: one per item id |
| `PANT` | one paint byte per item id (bits 0-1 colors, bit 2 patterns) |
| `KIND` | one byte per item id: the game's number for what it is (15: teaches a recipe) |
| `MAPP` | 4096 rows of 8 bytes: base part u16, item u16, width, height, depth, movable |
| `BLDG` | 128 rows of 6 bytes: item u16, floor variation u16, roof variation u16 |
| `DEXR` | words: the dex table row of each Pokedex slot (0xFFFF: none) |
| `RECI`, `COOK` | words: the item of each recipe / cooking variant |
| `DEXN`, `HABN`, `SKIL`, `REAC`, `PHOT`, `FRAM`, `FILT` | strings |
| `VILL` | strings: one per villager number of a save |
| `AREA` | strings: one per stage number |

Strings: u32 count, then each UTF-8 string ending in a 0 byte. Words: u32
count, then u16 values.

## Loading

The editor reads the pack with `src/save_editor/tables.*`. A pack that is
missing, larger than 16 MiB, of another format version, cut short, or has a
part that does not match its size is not used; the editor then shows numbers
(`Item 1234`, `Pokedex 3`) and everything else still works. The reason is
shown in the editor and written to the log. An item with no name in the pack
also shows its number.
