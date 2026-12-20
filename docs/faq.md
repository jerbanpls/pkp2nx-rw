# FAQ

### How does it work?

The game's own code runs directly on the Switch 1 CPU. PKP2NX fills in
what the Switch 1 is missing: a few newer CPU instructions, some system
calls and services, and the graphics.

### Which games work?

Pokopia only (its profile is in [`games/`](../games/)). PKP2NX is
maintained for Pokopia; for other games, use upstream
[Ounce2NX](https://github.com/traumzip/Ounce2NX).

### Does it work on stock firmware?

No. Each game is installed as an unsigned NSP, which needs Atmosphère with
signature patches.

### Why do I need my console's keys?

Only to pack the title (NSP) on your PC. Reading the dump needs no keys.
Never share your keyset.

### Why does building the shader pack take so long?

Every shader of the game is translated and compiled for the Switch 1 GPU on
your PC, once per game and update. How long that takes depends on the game
and your PC. A build that stops continues where it stopped.

### The compile part counts very slowly. Is that normal?

Yes. Part 3 (compiling) does the largest shaders first: they take the
longest and need the most memory. The count starts slow and speeds up a lot
later, so a slow start does not mean days of work. Once about 1% of the work
is done, the progress line shows the time left; that estimate allows for the
large shaders coming first.

### The shader build crashes my PC or WSL, or runs out of memory

The largest shaders need up to about 1.4 GB each while they compile. Limit
the build in the desktop app's **Settings** tab instead of starving the
whole system:

- **Threads**: how many compiles run at once (default: every CPU thread but
  two). Try about half of your threads.
- **Memory**: how many GiB the compiles may use (default: the free memory
  minus 2 GiB). Set it a few GiB below what the system (or WSL2) has.

Fewer threads with enough memory is safer than many threads on little
memory. In WSL2, give WSL more memory in WSL Settings rather than less, then
run `wsl --shutdown` and start it again. Stopping the build to change these
settings loses no work: it continues where it stopped.

### How do I get ffmpeg, or make the movie pack?

On Windows with PKP1.2.2 or newer, the app brings its own ffmpeg: just click
**Re-encode movies**. Otherwise, follow the [movie guide](movies.md). It
shows each click for Windows, Linux and Mac.

### The screen stays black.

The console has no shader pack for the game yet. Build it and copy it to the
console.

### The game shows a black screen and goes back to the Home menu.

The game files on the SD card may be incomplete, for example after a copy
that stopped part way. From PKP1.2.1, the Switch says how many game files are
missing: run **Copy to the console** in the desktop app again. Game files
copied by hand are not checked.

### How do I update PKP2NX, or go back after an update?

Open the PKP2NX app in the homebrew menu, then **System → Updates**. **Undo
last update** puts the previous files back until you press **Keep this
update**. If the settings app does not start, open the separate **PKP2NX
Rescue** app in the homebrew menu. Coming from PKP1.1, install PKP1.2 once
with the desktop app first. PKP1.3 needs the desktop app once (next question).

### Updating to PKP1.3: why does it need the PC?

PKP1.3 lets your save grow as the game needs instead of stopping at 64 MiB,
which made saves fail once full (issue #5). The save sizes are part of the
installed title, so the title is rebuilt once and installed again; your save is
kept. With the desktop app: accept the update, open **Games → Pokopia**, build
the **title**, press **Copy the title only**, then install
`/switch/pkp2nx/install/Pokopia.nsp` on the Switch with your NSP installer. The
Switch's **System → Updates** says this update needs the PC. Every step for
each setup: [Updating to PKP1.3](../README.md#updating-to-pkp13).

### My save failed with "not enough free storage space"

Update to PKP1.3 and rebuild and install the title as above: before it, the save
could not grow past 64 MiB. Back up the save with JKSV first.

### The game shows a grey "?" instead of its icon.

The title was built without an icon. From PKP1.2.3, the desktop app takes the
game's own icon from your dump by itself: unpacking a `.nup` saves it next to
the dump as `icon.jpg`, and an `icon.jpg` you keep beside your dump counts too.
You can also pick any picture yourself (JPG, PNG, WebP, HEIC and more).

1. In the desktop app, open **Games**, then your game, then the **Title
   (NSP)** step. The **Icon:** line shows which icon the title gets.
2. No icon? Click **Choose an icon…** and pick a picture.
3. Click **Build again**, then **Copy the title only** (or **Copy what
   changed**).
4. On the Switch, install the new NSP from `/switch/pkp2nx/install/` over the
   old one with your NSP installer. Your save is not touched.
5. Clear the icon cache as in the next answer and restart the console.

Deleted the app's work folder? You only need to build the title again: your
Switch keeps the shader pack and movie pack you copied to it before.

### The game shows the wrong icon or name on the home screen.

The home screen caches them, even across a reinstall. Open **PKP2NX**
from the homebrew menu, press `R` to open **System**, go to **HOME menu icons**,
press **Check icons**, empty the cache and restart the console.

### Does it run docked?

It is untested. The runtime always draws 1280x720; docked, the console
scales that to the TV.

### What is the PKP2NX app in the homebrew menu for?

It changes each game's settings (`sdmc:/switch/pkp2nx/games/`). It does not
start games: each game starts from the home screen as its own title.

### Does it run on Windows?

Yes: download `PKP2NX-windows-x86_64.zip` (see the [README](../README.md#getting-started)).
If it gives you trouble, the Linux app in WSL2 is the fallback
([README](../README.md#getting-started)).

### How do I report a problem?

Turn on **Log detail** in the game's **Troubleshooting** settings, play
until the problem shows, then fetch the logs (**Console**, fetch logs in the
desktop app, or `sdftp.py pull-logs`). Share `last.log`, never game files.

### Does it support piracy?

No. Use only dumps of games you own, on a console you own. PKP2NX ships no
keys, no certificates, no game files and no download links.
