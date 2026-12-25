# Moving your Pokopia save to a Switch 1 (and back)

PKP2NX runs the game's own code, so a Pokopia save is the same set of files
everywhere: no conversion is needed. What you do need is to wrap the save the
way the Switch's save manager, **JKSV**, expects it, with a small header
file that belongs to *your* console. `scripts/pkp-save.py` does that for you.

**Confirmed so far:** a save copied from a PC onto a Switch Lite this way loaded
with all its progress (December 15, 2026). Saves from Eden and Ryujinx use the
same files, but nobody has tried one on a console yet: keep your backups until
you see your island.

## Where saves come from

| From | Works? | What you hand to the tool |
|---|---|---|
| Eden, Citron, Sudachi, suyu, yuzu | Same files (not yet tried on a console) | run `find`, use its number |
| Ryujinx | Same files (not yet tried on a console) | run `find`, use its number |
| A PC recomp build of Pokopia | **Confirmed** | its save folder (the one holding `G00` and `S00`), or a zip of it |
| Another Switch 1 with PKP2NX | Same as the confirmed case | that console's JKSV backup zip |
| A Switch 2 | No known way to copy the save off a Switch 2 today without Nintendo's online services, which a PKP2NX setup blocks. If you have the save's folders from somewhere, they are the same files. | the folder |

**Game version:** move a save to the same Pokopia version (PKP2NX supports
3.0.0 and 2.0.1a). A save from a newer version may not load on an older one.

## What you need

- PKP2NX set up and Pokopia starting on your Switch 1 ([setup guide](setup-guide.md)).
- **JKSV** (the Switch save manager homebrew) in `sdmc:/switch/`. Its
  backups must be **zip files**: in JKSV's settings, turn on **Export to ZIP**.
- A way to copy files to the SD card: the FTP app you use for PKP2NX, or a card reader.
- On the PC: Python 3 and this repository. Without git, download it from
  GitHub (**Code** > **Download ZIP**) and unzip it; run the commands below
  in that folder. Windows: use `py` in place of `python3`.

## Step by step: PC or emulator to Switch 1

**1. Close the game and the emulator** on both sides, and keep a copy of the
save you are moving (the tool never changes it, but a copy costs nothing).

**2. Make the Switch's own save once.** On the Switch, start Pokopia with the
user you want to play as, get past the start until the game has saved, then
close it from the HOME menu.

**3. Back up that save in JKSV.** Open JKSV, pick the same user, pick Pokopia,
and make a new backup. JKSV writes a zip, for example
`sdmc:/JKSV/Pokopia/Player - 2026-12-17_10-00-00.zip`. That zip carries your
console's header: the next step needs it.

**4. Copy that zip to your PC.** With your FTP app or a card reader, or let
the tool fetch every Pokopia backup over FTP (the FTP address comes from your
`.env`, as for `sdftp.py`):

```bash
python3 scripts/pkp-save.py pull --out ~/pkp-saves
```

**5. Build the zip to restore.** First see which saves the tool can find on
this PC:

```bash
python3 scripts/pkp-save.py find
```

```text
1  Eden               last changed 2026-12-17 09:12  ~/.local/share/eden/nand/user/save/...
2  Ryujinx            last changed 2026-12-10 21:40  ~/.config/Ryujinx/bis/user/save/...
```

Then build the zip, with your save (its number, a folder or a zip) and the
JKSV backup from step 3 as the header:

```bash
python3 scripts/pkp-save.py make-zip 1 --header "~/pkp-saves/Pokopia/Player - 2026-12-17_10-00-00.zip" --out "~/pkp-saves/Player - moved save.zip"
```

Replace `1` with the number `find` showed, or with a folder, for example:
`"~/Games/pokopia/save/account/0123456789abcdef0123456789abcdef"`. Replace
the two file names with yours.

**6. Copy the new zip to the Switch**, into the same folder the backup from
step 3 is in (for example `sdmc:/JKSV/Pokopia/`).

**7. Restore it in JKSV.** Open JKSV, pick the same user, pick Pokopia,
choose `Player - moved save` and restore it. Start Pokopia: your island should
be there.

If the game starts as a new, empty save, the header came from another
console or another user: do step 3 again on this console with this user and
build the zip again.

## Switch 1 to an emulator or a PC build

1. Back the save up in JKSV (zip) and copy it to the PC (step 4 above).
2. Start Pokopia in the emulator once so it makes its save folder, then close it.
3. Put the Switch save in its place (the emulator's old save is kept beside
   it as `<folder>.before-<time>`):

```bash
python3 scripts/pkp-save.py find
python3 scripts/pkp-save.py to-emulator "~/pkp-saves/Pokopia/Player - 2026-12-17_10-00-00.zip" "~/.local/share/eden/nand/user/save/0000000000000000/0123456789ABCDEF0123456789ABCDEF/0100000000000000"
```

Replace the second path with the folder `find` listed for your emulator. Ryujinx
keeps each save twice, in folders named `0` and `1`: use `0`, because it makes
`1` again from it at each start.

For a PC build, take plain folders without the JKSV header:

```bash
python3 scripts/pkp-save.py extract "~/pkp-saves/Pokopia/Player - 2026-12-17_10-00-00.zip" --out ~/pkp-saves/plain
```

## What the tool does and does not do

- It reads your save and writes only new files: the zip, or a new folder.
  In an emulator it moves the old save aside; it never deletes anything.
- It does not write to the Switch's SD card: you copy the zip there yourself.
- It does not change what is inside the save. The files are copied as they are.

## What is in a Pokopia save

| Folder | Files | What it holds |
|---|---|---|
| `S00` | `SYDAT.BIN` | system data (options) |
| `G00` | `CMNDAT.BIN`, `STGDAT01.BIN`, `STGDAT02.BIN`, `SCSHDAT.BIN` | your game: progress, islands, screenshots |
| `B00` | the same as `G00` | the game's own backup copy |
| `E00` | `EXT00.BIN` | extra data |
| `.nx_save_meta.bin` | (JKSV zips only) | JKSV's header for one console and user |
