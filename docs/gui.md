# The Desktop App

You give it your dump of a game, and it does everything up to the game on the
SD card: it builds the title and the shader pack and copies the files. There is
one for Windows (x64), one for Linux, and one for Macs with Apple silicon, which
is experimental. If the Windows one gives you trouble, the Linux one also runs
in Windows, with WSL2.

## AppImage

For Linux the app is one file, `PKP2NX-x86_64.AppImage`. There is nothing to
install. At its first start it unpacks its tools, a Python and its own source
into `~/.local/share/ounce2nx/` and works from there.

Your Linux has to have

- glibc 2.35 or newer, which means Ubuntu 22.04 or later,
- a graphics driver with OpenGL,
- FUSE. Without it, start the file with `--appimage-extract-and-run`.

Three things are good to have: `ffmpeg` for movies, `gio` with gvfs-mtp for
copies over USB, and zenity or kdialog to choose files in a window. Without
the last, you type paths; in WSL2 that can be a path of Windows.

What WSL2 needs is in the [computer notes](computer-notes.md#windows-through-wsl2-fallback).

From source, the app is `build/gui/pkp2nx-gui`, made by `make app` and then
`make gui` ([building.md](building.md)).

## The Pages

The first page always shows what to do next, in one large tile with one button:
choose your dump, prepare it, copy it to your Switch, finish there. **Prepare**
builds the title, the shader pack and the movie pack one after the other; you can
stop it and go on later. If the Switch does not answer, the tile says what to
look at. Below it are the four parts of the way; click one to see every step.
The light at the top right shows whether the last try to reach the Switch worked.

The arrow beside a page's name, or Escape, goes back.

Only one PKP2NX can be open at a time, so that two never write the same files.

### Saves

Copies the backup files of your save between the Switch and this PC. It finds
those made in the PKP2NX app on the Switch and those made with JKSV. Each copy is
checked before it counts, and no copy replaces another backup.

- **Make a Backup** backs up the save in use. Only the Switch can read that save,
  so this leaves a request on the card: the next time you open PKP2NX on the
  Switch, it asks once and makes the backup. Then copy it here.
- **Delete** removes one backup, after a question: from this PC, from the Switch,
  or from both. A deleted backup cannot be brought back.
- Putting a backup back happens in the PKP2NX app on the Switch.

With **Copy new backups here before each copy to the Switch** (normally off) that
is done first each time. If it fails, nothing is copied to the Switch.

### Connection

How the app gets to the SD card: over Wi-Fi with an FTP app on the console, over
USB, or a card reader. A button tests it. If you want to copy the files yourself,
see [usage.md](usage.md#copying-by-hand).

### Something Wrong?

Fetches the game's logs and crash reports from the Switch, copies the settings
app and Rescue there, and opens **Activity**: everything the tools have printed.
You can share that: IP addresses, title IDs and the console's serial number are
taken out of it. They are not taken out of the logs from the Switch.

### Setup

Opens from **Settings**, and by itself from the first page when something is
missing.

Lists what the app needs on this PC. If something is missing, it says how to get
it. Your keyset is chosen here too; the app looks for `~/.switch/prod.keys` by
itself. **Normal** shows what a player needs and whatever is missing; **Show All**,
at the top right, shows every part. There, under **Where Files Go**, you decide
where finished titles and packs go, and where there is room for the work on a
shader pack. **Build PKP2NX Itself** is there only when the app works from your own
copy of the source, on Linux and Mac; you do not need that to play.

**Vanilla Mode** plays Pokopia as it came: no mods, no cheats, and none of our tabs or
buttons in the game. It is off unless you turn it on. **Mods and Cheats Tabs** shows or hides the Mods, Cheats, and Testing tabs in the
game's own Settings. The app must reach your Switch for both. Close the game first;
the next start uses your choice.

### Every Step

Opens from the first page and from **Settings**. It lists every game that has a
profile, and with it the version you need, such as
"Version 1.1.1 (update 327680)". You cannot add a game here, because somebody
has to make patches for it first. **Overclocking Required** and **Overclocking
not required, but recommended** are listed apart, the second with our clocks.
**Settings** can hide games that are not finished.

Open a game and go through its steps:

1. **Game Dump**. Choose the folder with your dump: in it are `base/`, or
   `updates/<version>/`, or both, and in each of these `exefs` and `romfs`. If
   you have a `.nup` file, **Extract a NUP…** turns it into such a folder. The app
   takes only the update that the profile is for.
2. **Title (NSP)**. Builds what you install on the console. That is needed once,
   and again when the runtime's code changes; the step then says so. The icon is
   the game's own if there is an `icon.jpg` or `icon.png` next to your dump, and
   **Extract a NUP…** puts one there. Or use **Choose an Icon…** with any
   picture: JPG, PNG, BMP, GIF, PSD, and with ffmpeg also WebP, HEIC and AVIF.
   **Copy the Title Only** copies the title, and the settings app, which is
   small. A small receipt goes with the title, so that the settings app can
   install it.
3. **Game Modules**. You see this only for a game that loads more code while it
   runs. Its shaders are in that code, and only the console can get at it: copy
   the game, install the title and start it. The screen stays black, because
   there is no shader pack yet. After a minute, close it and press **Fetch the
   modules**.
4. **Shader Pack**. The long step: all of the game's shaders are extracted,
   translated and compiled. The app says about how much time is left. You may
   **Stop** it whenever you want; **Continue** goes on from there. When an
   update of the app brings a shader compiler that does some of them
   differently, the step opens again and does just these. It checks a pack
   that you chose yourself in the same way. When a new version only adds edited
   shaders, **Build Again** makes just those, in minutes, and puts them into
   `shaders.fix.pack` beside the pack. **Make Smaller** shows when your pack
   is still in the older, larger form. It writes the same shaders into about a
   quarter of the space. It takes minutes and builds nothing again. A copy to the
   console does the same first.
5. **Copy to the Console**. Shows what is on the console and what is newer here.
   **Copy What Changed** copies the difference.

Before the title there is **Handheld Clocks**: how fast the game asks the console
to run when it is not docked. After the shader pack there is **Movie Pack**, for
which you need ffmpeg. A Switch 1 cannot play movies that are larger than
1280x720 or have more than 30 frames per second, so these are re-encoded to fit.
If the pack lacks some, the step says how many.

Without its shader pack, or a movie pack it needs, a game does not run properly.
As long as one is missing, a line in amber on the game's page and in the list
reminds you.

**Remove…**, at the top of the page, deletes from the SD card what you choose, or
the whole game with **Uninstall Game**. It can also delete what the app has made
on this PC: the title, the packs, the files of the shader build. It never touches
your dump or the profile. If you deleted something on the card that the game
needs, the next copy brings it back.

### Settings

**App Colors**: as your system has them, or always light or dark.

How shader packs are built:

- **CPU Threads**: how many shaders are worked on at the same time, at most. If you do
  not choose, two fewer than your processor has, or one fewer if it has four or fewer.
- **Most Memory**: how many GiB they may use together, at most. If you do not choose,
  what is free, minus a quarter of your memory (2 GiB at least).

  Whatever you choose, a build leaves room for your other programs, and pauses
  while there is none (docs/faq.md).
- **Best of Two**: every shader is compiled in two ways, and the faster one is
  taken. The build takes far longer and the game gets a little faster. Normally
  off.
- **After a Change**: when some shaders of a finished pack are new, should all of it be
  written again (**Whole Pack**, the default), or only the new ones, into a
  small file next to it, `shaders.fix.pack` (**Small Pack**)? The small one is copied faster,
  but the old shaders stay on the card and take room.

**Unfinished Games** shows or hides games whose profile is not finished. They are
shown by default.

**Updates** is there if you downloaded a release:

- With **Check at Start** (normally off) the app asks GitHub for a newer release
  when it starts. It then asks you, but not while it is copying or building.
- **Update Now** downloads the file for your computer and compares it with the
  release's checksums. Those are signed with PKP2NX's key, the same one that
  the console's updates use. Then the app closes, and the new version starts.
- Your settings and games stay. The previous version stays, too: on Windows as
  `.pkp2nx-previous` next to the app, on a Mac as `PKP2NX.app.previous`, on Linux
  as the AppImage with `.previous` at the end.
- **Check for Updates** checks now. **Open Download Page** is for doing it by hand.
- **Test Builds** tells you about versions for testing as well. The app installs
  one only if you press **Update Now** for it.

## Afterward

On the console, open **PKP2NX** in the homebrew menu and press **Install**
([usage.md](usage.md#installing-the-title)). Or install
`sdmc:/switch/pkp2nx/install/<Name>.nsp` with your NSP installer. If the home screen shows an old icon or name, empty the console's icon cache: the
PKP2NX app on the Switch can do that, under **Something Wrong?**.

What you set in the desktop app is in `~/.config/ounce2nx/desktop.ini`.

## Prebuilt Tools

The AppImage does not build its tools on your PC; it brings them: the runtime,
the settings app, hacBrewPack, npdmtool, nacptool, uam, and the shader
translator, which has a .NET of its own. A release has them also in a zip, the
toolkit, for people who use the [command line](usage.md).

GitHub builds all this when a tag that starts with `v` is pushed, or when
somebody starts it by hand (`.github/workflows/release.yml`). The Linux files are
built on Ubuntu 22.04. The AppImage has to pass a test there, and on Debian,
Fedora and Arch Linux, before a draft of the release is made. How to do the same
at home: [building.md](building.md#release-builds).
