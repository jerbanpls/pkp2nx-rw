# Command Line

Everything the [desktop app](gui.md) does, you can also do in a shell. That is
handy for scripts, and if you build PKP2NX yourself ([building.md](building.md)).
All commands are for the folder of the checkout. In each new shell, first:

```bash
source scripts/env.sh
```

In this guide, `<dump>` is the folder of your dump, `<version>` the number of the
update and `<folder>` the folder of the game's profile. For Pokopia 3.0.0 that is
`720896` and `pokopia`.

## Set Up a Game

The scripts expect a dump like this one:

```
<dump>/updates/<version>/exefs/
<dump>/updates/<version>/romfs/
```

1. Tell the profile where it is. Copy `games/local.ini.template` to
   `games/<folder>/local.ini` and write into it:

   ```
   exefs = <dump>/updates/<version>/exefs
   ```

   Only the update that the profile is for is accepted. (To begin a profile for
   another game: [profile.md](profile.md#starting-one).)

2. Build the title. You get `build/games/<Name>.nsp`:

   ```bash
   make game PROFILE=games/<folder>
   ```

3. Copy the settings app, the game's code with the title, and the game's data:

   ```bash
   python3 -I scripts/sdftp.py push-settings
   python3 -I scripts/sdftp.py push-game games/<folder>
   python3 -I scripts/sdftp.py push-romfs games/<folder>
   ```

4. On the console, open **PKP2NX** in the homebrew menu and press **Install**
   ([more about it](#installing-the-title)). Or install
   `sdmc:/switch/pkp2nx/install/<Name>.nsp` with your NSP installer.

The game starts now, with a black screen. For a picture it needs a
[shader pack](#shader-pack).

## If Your Dump Is a NUP File

```bash
python3 -I tools/host/o2n_nup.py info <file.nup>
python3 -I tools/host/o2n_nup.py extract <file.nup> <dump> [--version <version>]
```

The first shows what is in the file. The second unpacks one update into
`<dump>/updates/<version>/`: the newest one, or the one you name. The game without
any update is version `0` and goes into `<dump>/base/`. If two programs are in the file, it takes the one for the
Switch 2; to have the other, give its ID with `--title-id`.

Such files are compressed with zstd. Python supports that from 3.14 on. For an
older one, there is the package `backports.zstd`; the Python that `make shader-tools`
makes, `external/shader-venv/bin/python3`, has it.

(The desktop app finds the profile's update by itself, even when it was merged
into the game.)

## Shader Pack

The Switch 1 has an older GPU that cannot run the game's shaders. They are
translated on the PC and put into one file, the shader pack. That can take hours,
a lot of room and a lot of memory, depending on the game. Choose folders outside
the checkout for it.

1. **Get the modules**, if the game loads code while it runs. There are shaders
   in it, and only the console can get at it. Start the game, wait a minute,
   close it. Then

   ```bash
   python3 -I scripts/sdftp.py pull-modules games/<folder>
   ```

   puts them into `modules/`, next to `exefs`. An update of the game has new ones.

2. **Extract** all shaders into a folder:

   ```bash
   external/shader-venv/bin/python3 -I tools/shaders/o2n_shextract.py \
       <dump>/updates/<version>/exefs <dump>/updates/<version>/romfs <extract dir>
   ```

3. **Build** the pack:

   ```bash
   python3 -I tools/shaders/o2n_shbuild.py --profile games/<folder> \
       --pack <pack dir>/shaders.pack <extract dir> <work dir>
   ```

From PKP1.5 the pack is written in a smaller form, about a quarter of the size.
Versions before that cannot read it: with one of them, nothing is drawn. A pack
changes from one form to the other in minutes, without building a shader:

```bash
external/shader-venv/bin/python3 -I tools/host/o2n_shpack.py --make-small <pack dir>/shaders.pack
external/shader-venv/bin/python3 -I tools/host/o2n_shpack.py --make-plain <pack dir>/shaders.pack
```

Use the second before you go back to PKP1.4.4 or older, then copy the pack again.

   You can stop this and start it again. Shaders that failed are named
   in `<work dir>/failed.txt`. Some options:

   | Option | Meaning |
   |---|---|
   | `-j N` | work on at most N shaders at the same time. By default, the number of processor threads minus two, or minus one if there are four or fewer |
   | `--mem-gib N` | let them use at most N GiB of memory. By default, what is free, minus a quarter of the memory (2 GiB at least) |
   | `--best-of-two` | compile each in two ways and take the faster result. Far slower, for very little gain |
   | `--keys FILE` | build only the shaders named in this file, one key per line, and what replaces them |
   | `--base PACK` | also take from this pack the shaders that are not built now |
   | `--fix-pack` | leave a finished pack alone and write what is new into a small file, see below |

   The finished shaders are in sixteen files in `<work dir>/store`. A work folder
   from PKP1.4-pre1 or older has a small file for each step of each shader instead;
   the first build takes them over and deletes them. An older version cannot
   read the store and would build every shader again. Before you go back to
   one, write the small files again:

   ```bash
   python3 -I tools/shaders/o2n_shb_store.py --unpack <work dir>
   ```

4. **Copy** it. Add `shader_pack = <pack dir>/shaders.pack` to the profile's
   `local.ini`, then:

   ```bash
   python3 -I scripts/sdftp.py push-pack games/<folder>
   ```

The pack is made from your game, so do not give it to anybody.

### When There Is a New uam

uam is the compiler, and a new version of PKP2NX can have a new one. Then build
the pack again with the same folders: only shaders that come out differently are
compiled, and those that failed before.
[`tools/shaders/uam/changes.json`](../tools/shaders/uam/changes.json) says for each
version which ones these are.

Normally the whole pack is written again. With `--fix-pack` it stays as it is, and
everything that is new since it was written goes into `shaders.fix.pack`, next to
it. Once that is more than a quarter of the pack, the pack is written again after
all, and the small file is deleted; the same happens when you build without the option.

Next to a pack there is a `shaders.uam.json`, which says which uam it was built
with. If you give the pack to the desktop app, that is how the app knows whether
it needs building again.

## Movies

A Switch 1 can play a movie of up to 1280x720. If the game has larger ones, let
ffmpeg (with libvpx) make them smaller:

```bash
python3 -I tools/host/o2n_movies.py --list <dump>/updates/<version>/romfs <work dir>
python3 -I tools/host/o2n_movies.py <dump>/updates/<version>/romfs <work dir>
```

The first only lists them. The second makes `<work dir>/movies.pack`; for even
smaller ones, add for example `--max 960x540 --fps 30`. If the game loads code
while it runs, get the modules first, as for the shader pack.

Then add `movie_pack = <work dir>/movies.pack` to `local.ini`, and copy it with
`sdftp.py push-movies games/<folder>`.

## How Files Get to the SD Card

`scripts/sdftp.py` gets to the SD card in one of three ways:

- over Wi-Fi, with an FTP app on the console. `O2N_FTP_HOST` in `.env` is its
  address. This is the way if you say nothing else.
- over USB, with a file transfer app on the console: `--via usb`. The PC needs
  `gio` and gvfs-mtp.
- in a card reader: `--via <folder where the card is>`.

`--via` comes before the command. Nothing outside `sdmc:/switch/pkp2nx/` is
changed. If a copy was interrupted, start it again.

| Command | Does |
|---|---|
| `push-game <profile>` | copies all but the game's data: code, title, `game.ini`, shader and movie pack |
| `push-romfs <profile>` | copies the parts of the game's data that are not there yet |
| `push-nsp <profile>` | copies the title |
| `push-ini <profile>` | copies `game.ini`, after you changed the profile |
| `push-pack <profile>` | copies the shader pack and its fix pack, if they are new |
| `push-movies <profile>` | copies the movie pack |
| `push-settings` | copies the settings app |
| `pull-logs [dir] [--game <profile>]` | gets the logs, into `private/logs/` if you name no folder |
| `pull-modules <profile>` | gets the modules that the runtime has saved |
| `ls [path]`, `rm <path>` | lists or deletes something in `sdmc:/switch/pkp2nx/` |
| `rm-game <profile> <part> ... [--yes]` | deletes parts of a game, or `all`. Without `--yes` it only says what it would delete |

There are a few more; `python3 -I scripts/sdftp.py --help` lists them all.

A new title has to be installed again. That does not touch your save, as long as
its title ID is the same.

### The Folder's Old Name

Setups made before PKP1.2-pre3 have the folder `sdmc:/switch/ounce2nx/`.
PKP2NX renames it to `sdmc:/switch/pkp2nx/` by itself, keeping every file:

1. Once no update can be undone (after **Keep This Update**, or on a console
   that never updated in the app), the settings app allows the rename. The
   **Updates** page says so. It also sets the old recovery kit aside in
   `updates/` and installs its own copy of PKP2NX Rescue (the old one is kept
   in `updates/` too).
2. The next time the game starts, it renames the folder before it opens
   anything in it. The game's log says `moved the folder`.

Until then everything keeps using the old folder, and the desktop app and
`sdftp.py` write there. Do not make `sdmc:/switch/pkp2nx/` by hand on such a
setup: a new folder without `games/` is ignored and stops the rename. After
the rename, test builds from before PKP1.2-pre3 are refused, because they
only know the old folder.

## Copying by Hand

If you have a card reader, the tools can copy to it and check what they copy:
in the desktop app choose **SD Card Folder** on the **Connection** page, in a shell
use `--via <card folder>`. That is easier than what follows, which is for doing
all of it yourself.

One file must be made first, the game's `game.ini`. No console is needed:

```bash
python3 -I scripts/sdftp.py write-ini games/<folder> build/game.ini
```

Now copy these. On the card, `<folder>` is what the `folder` line in
`profile.ini` says. For a dump without an update use `base/` in place of
`updates/<version>/`.

| From the PC | To the SD card |
|---|---|
| `build/PKP2NX.nro` | `/switch/pkp2nx/PKP2NX.nro` |
| `build/games/<Name>.nsp` | `/switch/pkp2nx/install/<Name>.nsp` |
| `build/game.ini` | `/switch/pkp2nx/games/<folder>/game.ini` |
| of `<dump>/updates/<version>/exefs/` the files `main`, `main.npdm`, `rtld`, `sdk`, and `subsdk0`, `subsdk1` and so on, as many as there are | `/switch/pkp2nx/games/<folder>/updates/<version>/exefs/` |
| all of `<dump>/updates/<version>/romfs/` | `/switch/pkp2nx/games/<folder>/updates/<version>/romfs/` |
| `shaders.pack`, and `shaders.1.pack`, `shaders.2.pack` and so on, if there are any | `/switch/pkp2nx/games/<folder>/` |
| `movies.pack`, if the game needs one | `/switch/pkp2nx/games/<folder>/movies.pack` |

If the desktop app built them, titles are in `titles/` and packs in
`packs/<folder>/` of the output folder you chose. If you chose none, look in
`build/games/` for titles; where the pack is, the **Shader Pack** step says. For
the AppImage, `build/` and `scripts/` are in a folder below
`~/.local/share/ounce2nx/checkouts/`.

**Files of 4 GiB and more** do not fit on a card with FAT32. In place of such a
file make a folder with its name and `.o2n-parts` at the end, and put the file
into it in pieces of 4294901760 bytes. The pieces are called `0`, `1`, `2` ...; the
game sees one file. This makes up to ten of them:

```bash
mkdir <file>.o2n-parts
split -b 4294901760 -d -a 1 <file> <file>.o2n-parts/
```

A copy by hand is not checked at start. The desktop app writes
`romfs.o2n-expect` beside the `romfs` folder before it copies the game files
(their count and total size); if the card then holds fewer, the Switch shows
"The game files on the SD card are incomplete" instead of starting the game.
After a copy by hand, compare the number of files and the total size of the
`romfs` folder on the card with the one on your PC.

The desktop app also checks the dump itself before it copies anything. For a
game version whose `version.ini` lists `romfs_files` and `romfs_bytes` (the
Pokopia 3.0.0 dump: 45 files, 7.65 GiB), a `romfs` folder with fewer files or
under 99% of the bytes is refused with a message that says how many files it
found. That catches a dump or an extraction that never finished, which the
count on the card cannot (it only knows what your PC started with).

Finally, install `/switch/pkp2nx/install/<Name>.nsp` with your NSP installer. The
settings app cannot install a title that was copied by hand: the receipt it goes
by is missing.

Two things you may want from the card:

- `/switch/pkp2nx/games/<folder>/logs/`: the game's logs.
- `/switch/pkp2nx/games/<folder>/modules/*.nro`: the modules for the shader pack.
  They go into `<dump>/updates/<version>/modules/`.

## Settings App

**PKP2NX** in the homebrew menu is for settings and updates. You start games from
the home screen. What you change here takes effect the next time the game
starts.

**Graphics Settings** has **Prioritize Performance**, **Prioritize Graphics** and **Custom**. Under **Custom**
are all picture settings, also those that only this game has: **Shadows**, for
example, and **Texture Detail**, where less looks softer and leaves more memory
free. The [settings guide](settings.md) says what each one does and costs.

### Installing the Title

After the desktop app (or `sdftp.py`) has copied a title that is not installed yet,
the first page begins with **Finish installing Pokopia**. Press it, and wait until
it says that the game is on the HOME Menu. The console needs signature patches
for this, as with any installer.

- It installs only the title of this game, as the desktop app packed it. Beside
  `install/<Name>.nsp` lies a receipt, `<Name>.install.ini`, with the file's size
  and checksum; if they do not match, nothing is installed. It is no installer
  for other files.
- It goes to the SD card. A title that is in the system memory now is renewed
  there. Your save is not touched.
- The title you had stays until the new one is complete and checked. You can
  cancel until then. If the power goes, open the app and press **Install** again.
- **Something Wrong?** has **Check or Repair**, which compares the installed title
  with the file from your PC and replaces damaged parts. It also says why a
  title cannot be installed, for example when an older desktop app copied it.

Your NSP installer works as before, if you prefer it.

### What Else Is There

Under **Something Wrong?** you see how the last start of a game went, and

- **HOME Menu Icons**, for when the home screen shows an old icon or name. Press
  **Check Icons**, empty the cache, and restart the console.
- **Delete Logs**, which deletes those of all games.

**Saves** backs up the game's save to `sdmc:/switch/pkp2nx/saves/` and restores it. The
backups are ordinary zips, laid out as JKSV does it, and JKSV's own backups are in the
list, too. What happens in a restore: [settings.md](settings.md#saves).

Did you change too much? **Reset to Defaults** on a game's page deletes the file
with your choices, `settings.ini`, and every row shows its default again. The
game itself and its saves stay as they are.

**Remove**, at the end of a game's page, makes room on the SD card. With **Remove
files** you choose what goes: the game's data (with its add-ons) or code, the shader pack or its fix
pack, the movie pack, logs, settings, or the title file in `install/` with its
receipt. **Uninstall Game** takes all of it. The title on the home screen stays until you delete it in
the console's own System Settings, under Data Management.

Each game has its settings in a file, `sdmc:/switch/pkp2nx/games/<folder>/settings.ini`,
which you can also edit. `config/settings.ini.example` explains every key. The app writes
down what you chose; what is not in the file is at its default, which a new version can
improve. Lines the app does not know stay as they are. A file from an older version names every
key: **Reset to Defaults** opens them again. The main ones:

| Key | Values | Effect |
|---|---|---|
| `render` | `1280x720` and smaller, in 16:9 | the size of the picture that the game draws |
| `upscaling` | `none`, or a method that the game's page offers | how a smaller picture gets to 1280x720 |
| `dynamic`, `dynamic_floor` | `off` or `on`; a size below `render` | if the game is too slow for the limit, it draws a smaller picture, but never below the second key's size |
| `fps_limit` | `20` to `60`, `off` | no more frames per second than this. Without the key `30` |
| `texture_size` | `full`, `2048`, `1024`, `512`, `256`, `128` | textures are no larger than this, which saves memory |
| `fourth_core` | `off`, `service`, `shared`, `on` | the console's fourth processor core works too: for our graphics thread (`service`), also for the game's helper threads (`shared`), or for threads of the game that ask for it (`on`) |
| `ram_compression` | `off`, `on` | memory that the game is not using is compressed when little is left |
| `extra_memory` | `off`, `on` | only for a console that was fitted with more than 4 GB: the game may use about 550 MB more, as the graphics driver refuses blocks from 4 GB on. Off, it keeps to about what a normal console has. Experimental |
| `online_events` | `off`, `on` | the game believes that it is online and that its clock is right, so dated events begin. Nothing is sent, unless you set up a Cloud server of your own |
| `clock_date` | `real`, `YYYY-MM-DD` | fixed start date for the game clock (noon UTC of that date) or the console's own clock (`real`) |
| `cloud_host` | `<IPv4 address>` | optional address, such as `192.0.2.10`, of your self-hosted `pkp2nx-cloud-server` on the local network; a host name does not work (default empty). With the server's `cloud_ca.der` on the SD card, the game's island addresses lead there; **Extras → Your Island Server** in the app sets both. Island time is asked for only while **Testing** is on, and is written to the log |
| `cloud_time_port` | `1` to `65535` | optional HTTP port for island time sync on your `cloud_host` (default `8080`) |
| `option` | `<name> on`, `<name> off` | switches one of the game's own options |
| `overlay` | `off`, `on` | frame rate, memory and the last lines of the log, at the bottom of the screen |
| `loading_screen` | `light`, `dark`, `ditto`, `off` | the picture while the game starts; `ditto` is the game's own loading screen, which your console saves the first time you load a world and shows from the next start on (`light` until then; the default); `off` leaves the game's own black screen |
| `video_capture` | `off`, `on` | lets the console record videos, for which the game gets 96 MiB less |
| `system_language` | `on`, `off` | experimental, default on: tell the game the console's own language (fixes Korean and Chinese consoles starting in English; no rebuild needed) |
| `log_level` | `off`, `error`, `info`, `debug`, `trace` | how much goes into the log; Pokopia logs at `info` or more anyway while its Testing Features switch (`mods.ini` `testing = on`) is on, without changing this value |
| `diagnostics` | `off`, `on` | writes down what is drawn. Slow; not for playing |
| `gpu_timing` | `auto`, `on`, `off` | GPU timestamps for the log's frame pacing summary; `auto` (the default) takes them only when `log_level` is `info` or more, so with no log they cost nothing |

## Mystery Gift from Your Own Gift Files

The game receives Mystery Gifts through the console's delivery cache, which
Nintendo's servers fill on a Switch 2. PKP2NX has no access to those servers
and **contains no gifts**. If you have gift files that you obtained yourself,
PKP2NX can hand them to the game:

1. Turn on **Online Events** for the game in the settings app.
2. Copy the files to `sdmc:/switch/pkp2nx/games/<folder>/gifts/<directory>/`
   (`/switch/ounce2nx/...` on setups from before the rename). For Pokopia the
   directory the game reads is `normal`, for example
   `.../games/pokopia/gifts/normal/`.
3. Start the game and open its Mystery Gift screen.

Names may use `A-Z a-z 0-9 _ - .` (1 to 31 characters); other files are
skipped. At most 8 directories of 100 files each, 1 MiB per file and 4 MiB in
all. The files are read once when the game starts; add or remove files with
the game closed. The log says how many were found (`gifts: ...`) and which
ones the game opened. The game ignores files it does not recognize. To stop,
delete the `gifts` folder or turn Online events off.

## Logs

A game writes a log only if you want one: turn on **Log Detail** in its
**Troubleshooting** settings, play, and fetch it. (Pokopia: while the
Testing tab's **Testing Features** switch is on, the game logs at Normal
anyway.)

```bash
python3 -I scripts/sdftp.py pull-logs
```

On the card they are in `games/<folder>/logs/`. `last.log` is from the last time you
started the game, `prev.log` from the time before.
