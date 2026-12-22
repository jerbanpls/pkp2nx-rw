# Command line

The desktop app ([gui.md](gui.md)) does all of this for you. These are the
same steps by hand, for a build from source ([building.md](building.md)).
Run `source scripts/env.sh` first in every new shell.

## Set up a game

A dump is a folder with `exefs` and `romfs` side by side, for example
`<dump>/updates/<version>/exefs` and `<dump>/updates/<version>/romfs`.

For a game that already has a profile in `games/`:

```bash
cp games/local.ini.template games/<folder>/local.ini
# edit it: exefs = <dump>/updates/<version>/exefs
```

The dump must be the update the profile names (`version` in
`games/<folder>/profile.ini`); another one is refused.

For a game without a profile:

```bash
python3 -I scripts/pack-game.py new <dump>/updates/<version>/exefs "<Name>" <folder>
```

Then build the title and copy everything:

```bash
make game PROFILE=games/<folder>                  # build/games/<Name>.nsp
python3 -I scripts/sdftp.py push-settings         # the settings app
python3 -I scripts/sdftp.py push-game games/<folder>
python3 -I scripts/sdftp.py push-romfs games/<folder>
```

Install `sdmc:/switch/pkp2nx/install/<Name>.nsp` with your NSP installer.
Without a shader pack the game runs but draws nothing.

### A dump in a NUP file

```bash
python3 -I tools/host/o2n_nup.py info <game>.nup
python3 -I tools/host/o2n_nup.py extract <game>.nup <dump> [--version <version>]
```

`extract` writes one update (the newest by default; `0` is the base game) to
`<dump>/updates/<version>/`. The desktop app writes the update the profile
is made for by itself, merged into the base game or not. A file with two programs gives the Switch 2
one; `--title-id` picks another. zstd needs Python 3.14 or the
`backports.zstd` package (the extractor's Python from `make shader-tools`
has it).

## Shader pack

The Switch 1 GPU cannot run Switch 2 shaders, so each one is translated
ahead of time into the game's shader pack. The time, disk space and memory
this takes depend on the game. Keep the outputs outside the checkout.

1. Games that load code at run time keep
   shaders in those modules. Start the game once on the console, wait a
   minute, close it, then:

   ```bash
   python3 -I scripts/sdftp.py pull-modules games/<folder>
   ```

   The modules land in `modules/` next to the dump's `exefs`. Fetch them
   again after a game update.

2. Extract the shaders:

   ```bash
   external/shader-venv/bin/python3 -I tools/shaders/o2n_shextract.py \
       <dump>/updates/<version>/exefs <dump>/updates/<version>/romfs <extract dir>
   ```

3. Translate, compile and pack them:

   ```bash
   python3 -I tools/shaders/o2n_shbuild.py --profile games/<folder> \
       --pack <pack dir>/shaders.pack <extract dir> <work dir>
   ```

   A rerun continues where it stopped. Options: `-j N` processes at once
   (default: every CPU thread but two), `--mem-gib N` memory for compiles
   (default: the free memory minus 2 GiB), `--best-of-two` builds each shader a second way
   and keeps the better one (much slower, very small gain). Shaders that
   failed are listed in `<work dir>/failed.txt`.

   After a new uam (a new version of Ounce2NX), a rerun compiles only the
   shaders the new uam changes, plus the ones that failed.
   [`tools/shaders/uam/changes.json`](../tools/shaders/uam/changes.json)
   lists, for each uam version, which shaders it can change. With
   `--fix-pack`, a rerun writes only the shaders that differ from the pack
   already there, to `shaders.fix.pack` next to it, and leaves the pack as
   it is. The fix pack holds every change since the pack was written. Once
   the changes pass a quarter of the pack, the whole pack is written again
   and the fix pack removed. Without `--fix-pack`, the whole pack is written
   and a fix pack next to it removed.

   Each build writes `shaders.uam.json` next to the pack: which uam built
   it. The desktop app uses it to tell when a pack chosen by hand needs
   building again.

4. Set `shader_pack = <pack dir>/shaders.pack` in `games/<folder>/local.ini`
   and copy it:

   ```bash
   python3 -I scripts/sdftp.py push-pack games/<folder>
   ```

A shader pack holds code made from your dump. Do not share it.

## Movies

Some games ship movies larger than the Switch 1 can decode smoothly. This
re-encodes them to at most 1280x720 (needs `ffmpeg` with libvpx):

```bash
python3 -I tools/host/o2n_movies.py --list <dump>/updates/<version>/romfs <work dir>
python3 -I tools/host/o2n_movies.py [--max 960x540] [--fps 30] \
    <dump>/updates/<version>/romfs <work dir>     # writes <work dir>/movies.pack
```

For a game that loads code at run time, fetch its modules first (as for the
shader pack). Set `movie_pack = <work dir>/movies.pack` in `local.ini`, then
run `sdftp.py push-movies games/<folder>`.

## Copying to the console

`scripts/sdftp.py` writes only under `sdmc:/switch/pkp2nx/`. It uses FTP
by default (`O2N_FTP_HOST` in `.env`). Put `--via usb` before the command for
the console's USB file transfer app (needs `gio` and gvfs-mtp), or
`--via <folder>` for a card reader. A copy that stopped can be run again.

| Command | What it does |
|---|---|
| `push-game <profile>` | the game's code, `game.ini`, shader pack, movie pack and title |
| `push-romfs <profile>` | the game's data (only what differs) |
| `push-nsp <profile>` | the title only |
| `push-pack <profile>` | the shader pack only (with its fix pack; unchanged files are skipped) |
| `push-movies <profile>` | the movie pack only |
| `push-ini <profile>` | the game's `game.ini` only (after a profile change) |
| `push-settings` | the settings app |
| `pull-modules <profile>` | the modules the runtime saved |
| `pull-logs [dir] [--game <profile>]` | the logs, into `private/logs/` by default |
| `ls [path]`, `rm <path>` | list or delete under `sdmc:/switch/pkp2nx/` |
| `rm-game <profile> <part> ... [--yes]` | delete parts of a game on the card, or `all` (lists only without `--yes`) |

After a new title (`push-nsp`), install it again. Settings and save data
stay as long as the title ID stays the same.

### The folder's old name

Setups made before PKP1.2-pre3 have the folder `sdmc:/switch/ounce2nx/`.
PKP2NX renames it to `sdmc:/switch/pkp2nx/` by itself, keeping every file:

1. Once no update can be undone (after **Keep this update**, or on a console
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

## Copying by hand

The simplest way without Wi-Fi or USB: put the SD card in a card reader and
let the tools copy to it. In the desktop app choose **SD card folder** on
the **Console** page; on the command line put `--via <card folder>` before each
`sdftp.py` command.

To copy every file yourself, first write the game's `game.ini` (needs no
console):

```bash
python3 -I scripts/sdftp.py write-ini games/<folder> build/game.ini
```

Then copy these to the SD card. `<folder>` is the `folder` key in the
game's `profile.ini`; `<version>` is the dump's update number, such as
`655360` (a base game dump goes into `base/` instead of
`updates/<version>/`).

| On the PC | On the SD card |
|---|---|
| `build/PKP2NX.nro` | `/switch/pkp2nx/PKP2NX.nro` |
| `build/games/<Name>.nsp` | `/switch/pkp2nx/install/<Name>.nsp` |
| `build/game.ini` (written above) | `/switch/pkp2nx/games/<folder>/game.ini` |
| from `<dump>/updates/<version>/exefs/`: `main`, `main.npdm`, `rtld`, `sdk` and `subsdk0` to `subsdk9` (those there) | `/switch/pkp2nx/games/<folder>/updates/<version>/exefs/` |
| everything in `<dump>/updates/<version>/romfs/` | `/switch/pkp2nx/games/<folder>/updates/<version>/romfs/` |
| `shaders.pack` and its parts `shaders.1.pack`, `shaders.2.pack`, ... | `/switch/pkp2nx/games/<folder>/` |
| `movies.pack` (if you made one) | `/switch/pkp2nx/games/<folder>/movies.pack` |

A pack built by the desktop app is in `packs/<folder>/` of the output folder
you chose, or else in the game's work folder (the Shader pack step names
it). Titles are in `titles/` of the output folder, or else `build/games/`.
The AppImage's checkout, with `build/` and `scripts/`, is in
`~/.local/share/ounce2nx/checkouts/`.

FAT32 cannot store a file of 4 GiB or more. Put such a RomFS file on the
card as a folder `<name>.o2n-parts` holding parts `0`, `1`, ... of
4294901760 bytes each (the last one shorter), at most 10 parts with the
command below. The game sees them as one file:

```bash
mkdir "<name>.o2n-parts"
split -b 4294901760 -d -a 1 "<name>" "<name>.o2n-parts/"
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

Then install `/switch/pkp2nx/install/<Name>.nsp` with your NSP installer.

The other direction, also by hand:

- Game modules (for the shader pack): copy
  `/switch/pkp2nx/games/<folder>/modules/*.nro` from the card into
  `<dump>/updates/<version>/modules/`.
- Logs: `/switch/pkp2nx/games/<folder>/logs/` (each game's own).

## Settings app

Start **PKP2NX** from the homebrew menu. It lists the games; each has
**Graphics**, **Game options**, **Extras**, **Troubleshooting** and
**Details**. A change applies at the game's next start. It does not start
games: each game starts from the home screen.

**Game options** holds each game's own rows, such as **Texture detail**
(how sharp textures are, lower leaves more memory free) and the sizes of
its shadow maps.

**System** shows the last run's result and **HOME menu icons**: after a new
icon or name, press **Check icons**, empty the cache and restart the
console. **Delete logs** deletes the logs of every game.

**Reset to defaults** on a game's page sets all of its settings back to
their defaults: it deletes the game's `settings.ini`, so the game starts as
after a fresh install.

**Remove** at the bottom of a game's page deletes the game's files on the
SD card. **Remove files** lets you pick parts: game data, game code, shader
pack, shader fix pack, movie pack, logs, settings, and the title file in
`install/`. **Uninstall game** deletes all of them. Then delete the
installed title in System Settings > Data Management.

The settings are saved per game in
`sdmc:/switch/pkp2nx/games/<folder>/settings.ini`
(`config/settings.ini.example`):

| Setting | Values | Meaning |
|---|---|---|
| `render` | `1280x720` or a smaller 16:9 size | the size the game draws at |
| `upscaling` | `none` or one of the game's methods | how a smaller picture is brought to 1280x720 |
| `fps_limit` | `off`, `20` to `60` | the highest frame rate (default 30) |
| `dynamic` | `off`, `on` | lower the resolution when the game cannot hold the limit |
| `dynamic_floor` | a size below `render` | how far dynamic resolution may go |
| `texture_size` | `full`, `2048`, `1024`, `512`, `256`, `128` | the largest texture size; smaller saves memory |
| `fourth_core` | `off`, `service`, `on` | use the console's fourth core: `service` for Ounce2NX's graphics thread, `on` also for game threads that ask for it |
| `ram_compression` | `off`, `on` | when memory runs short, pack away memory the game is not using |
| `online_events` | `off`, `on` | simulate an online check and network clock so dated events unlock; nothing is sent unless a self-hosted Cloud server is set up |
| `clock_date` | `real`, `YYYY-MM-DD` | fixed start date for the game clock (noon UTC of that date) or the console's own clock (`real`) |
| `cloud_host` | `<host or IP>` | optional IP/host of your self-hosted `pkp2nx-cloud-server` on the local network (default empty) |
| `cloud_time_port` | `1` to `65535` | optional HTTP port for island time sync on your `cloud_host` (default `8080`) |
| `option` | `<name> on` or `<name> off` | one of the game's options |
| `overlay` | `off`, `on` | a status strip at the bottom of the screen |
| `loading_screen` | `light`, `dark`, `off` | the picture while the game starts; `off` leaves the game's own black screen |
| `video_capture` | `off`, `on` | allow video recording (sets 96 MiB aside) |
| `system_language` | `on`, `off` | experimental, default on: tell the game the console's own language (fixes Korean and Chinese consoles starting in English; no rebuild needed) |
| `log_level` | `off`, `error`, `info`, `debug`, `trace` | how much goes into the log; Pokopia logs at `info` or more anyway while its Testing features switch (`mods.ini` `testing = on`) is on, without changing this value |
| `diagnostics` | `off`, `on` | rendering dumps; slow, leave off to play |
| `gpu_timing` | `auto`, `on`, `off` | GPU timestamps for the log's frame pacing summary; `auto` (the default) takes them only when `log_level` is `info` or more, so with no log they cost nothing |

## Mystery Gift from your own gift files

The game receives Mystery Gifts through the console's delivery cache, which
Nintendo's servers fill on a Switch 2. PKP2NX has no access to those servers
and **contains no gifts**. If you have gift files that you obtained yourself,
PKP2NX can hand them to the game:

1. Turn on **Online events** for the game in the settings app.
2. Copy the files to `sdmc:/switch/pkp2nx/games/<folder>/gifts/<directory>/`
   (`/switch/ounce2nx/...` on setups from before the rename). For Pokopia the
   directory the game reads is `normal`, for example
   `.../games/pokopia/gifts/normal/`.
3. Start the game and open its Mystery Gift screen.

Names may use `A-Z a-z 0-9 _ - .` (1 to 31 characters); other files are
skipped. At most 8 directories of 100 files each, 1 MiB per file and 4 MiB in
all. The files are read once when the game starts; add or remove files with
the game closed. The log says how many were found (`gifts: ...`) and which
ones the game opened. The game ignores files it does not recognise. To stop,
delete the `gifts` folder or turn Online events off.

## Logs

Logs are off by default. Set **Log detail** in the game's
**Troubleshooting** settings, play, then fetch them. (Pokopia: while the
Testing tab's **Testing features** switch is on, the game logs at Normal
anyway.)

```bash
python3 -I scripts/sdftp.py pull-logs --game <profile>
```

Each game keeps its logs in `games/<folder>/logs/` on the SD card.
`last.log` is the latest start, `prev.log` the one before.
