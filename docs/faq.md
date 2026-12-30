# FAQ

### Is PKP2NX an emulator?

A Switch 1 can run most of a Switch 2 game's code as it is, so nothing is
emulated. PKP2NX replaces the rest: some CPU instructions the older chip does
not know, the system calls and services that are new, and all of the graphics.

### How many games does it run?

One: Pokopia, with its profile in [`games/`](../games/). For any other game, look
at [Ounce2NX](https://github.com/traumzip/Ounce2NX), which PKP2NX began on.

### Can I use it without custom firmware?

No. You need Atmosphère with signature patches. The title you install is one you
made yourself, and the stock firmware takes only what Nintendo has signed.

### What does PKP2NX need my keys for?

A title (NSP) is encrypted, and your PC needs the keys to pack it. Nothing else
uses them, not even reading your dump. Do not give them to anybody.

### Why must my PC build a shader pack, and why does that take hours?

The GPU of the Switch 1 does not understand the game's shaders. Your PC has to
translate and compile all of them, thousands in a large game. It does that once,
and again when the game gets an update. You can stop at any time: next time it
goes on from there.

### The compile part counts very slowly. Is that normal?

Yes. Part 3 (compiling) does the largest shaders first: they take the
longest and need the most memory. The count starts slowly and speeds up a
lot later, so a slow start does not mean days of work. Once about 1% of the work
is done, the progress line shows the time left; that estimate allows for the
large shaders coming first.

### The shader build crashes my PC or WSL, or runs out of memory

In versions after PKP1.4-pre2, a build looks after your computer by itself:

- It lets your other programs go first, and leaves them at least two processor
  threads (one of up to four, else two) and a quarter of the memory (2 GiB at least).
- It looks at the free memory every second. When other programs need it, the
  build starts nothing new; when it gets really low, it stops one shader and
  does it again later, with fewer at the same time. After two quiet minutes it
  tries one more at a time again.
- When there is no room at all, it says **paused: this computer is short of
  memory** and goes on by itself once there is. Close other programs to help it.
  After 30 minutes without room it stops. Nothing that is finished is lost: build
  again, and it goes on from there.

The largest shaders need up to about 1.4 GB each, so with little memory the
build takes longer. You can hold it back further in the desktop app's
**Settings**, with **Threads** and **Memory**: both are the most it may
use.

Older versions had no such care: there, set **Threads** to about half of your
threads and **Memory** a few GiB below what the system (or WSL2) has. In WSL2,
give WSL more memory in WSL Settings rather than less, then run `wsl
--shutdown` and start it again. Stopping the build to change these settings
loses no work: it continues where it stopped.

### The work folder takes far more space than its files

Through PKP1.4-pre1, the desktop app kept its finished shaders in nearly 500,000
small files. Drives formatted as exFAT give each of them a large block, so 8 GB of
them could take 60 GB. From PKP1.4-pre2 they are in sixteen files, which take about
8 GB on every drive. The next time you build the shader pack, the app puts the old
files together by itself; no finished shader is lost.

To move the work folder to another drive and keep what is built:

1. Wait until no build is running, then close the desktop app.
2. Find the work folder that has the `pokopia` folder in it. Copy everything in
   it to a new, empty folder on the other drive.
3. Open the app, then **See Every Step**, **Shader Pack**, **Change the work
   folder…**, and choose the new folder (the one that now has `pokopia` in it).
4. Click **Build Again** (or **Continue**). The pack is written anew.
5. Delete the old folder only when that is done. Without an output folder under
   **Settings**, **Open Setup**, your finished pack was in there too.

### How do I get ffmpeg, or make the movie pack?

On Windows with PKP1.2.2 or newer, the app brings its own ffmpeg: just click
**Re-encode Movies**. Otherwise, follow the [movie guide](movies.md). It
shows each click for Windows, Linux and Mac.

### I hear the game, but the screen stays black.

Is the shader pack on the console? Without it the game runs, but nothing can be
drawn. Build it in the desktop app and copy it.

Did you go back to PKP1.4.4 or older? Those versions cannot read the smaller shader
pack of PKP1.5. Update again, or [change the pack back](usage.md#shader-pack).

### Can the shader pack be smaller?

Yes, from PKP1.5, and it happens by itself. New packs are made small from the start.
If you have an older pack, the desktop app makes it smaller the next time you copy to
the console. It takes minutes, happens once, and needs as much free space on your computer
as the pack takes now. The pack shrinks to about a quarter of its size, with every shader still
in it. To do it without copying, go to **See Every Step → Shader Pack** and select
**Make Smaller**.

Your Switch needs PKP1.5 and one start of the game before it gets the smaller pack. If
**PKP2NX Rescue** can still bring back a version from before PKP1.5, the smaller pack
is copied after the next update. Until then, the app leaves the old one on the console
and tells you why.

### The game shows a black screen and goes back to the HOME menu.

The game files on the SD card may be incomplete, for example after a copy
that stopped part way. From PKP1.2.1, the Switch says how many game files are
missing: run **Copy to the Console** in the desktop app again. Game files
copied by hand are not checked.

### How do I update PKP2NX, or go back after an update?

Open the PKP2NX app in the homebrew menu, then **App Settings → Updates** (**This App** in
PKP1.4, **System** before that). **Undo
last update** puts the previous files back until you press **Keep this
update**. If the settings app does not start, open the separate **PKP2NX
Rescue** app in the homebrew menu. Coming from PKP1.1, install PKP1.2 once
with the desktop app first. PKP1.3 needs the desktop app once (next question).

### Updating to PKP1.3: why does it need the PC?

PKP1.3 lets your save grow as the game needs instead of stopping at 64 MiB,
which made saves fail once full (issue #5). The save sizes are part of the
installed title, so the title is rebuilt once and installed again; your save is
kept. With the desktop app: accept the update, select **Prepare Pokopia**, then **Copy and
install**. Then open **PKP2NX** in the Switch's homebrew menu and press **Install** (or
install `/switch/pkp2nx/install/Pokopia.nsp` with your NSP installer). Every step:
[PKP1.3 steps](https://pkp2nx.com/install#update-13).

### My save failed with "not enough free storage space"

Update to PKP1.3 and rebuild and install the title as above: before it, the save
could not grow past 64 MiB. Back up the save with JKSV first.

### PKP2NX on the Switch does not offer to install the title.

It offers a title only while it differs from the installed one. If you expect
one, look under **Something Wrong?**: it says what is missing. Mostly the title
was copied by an older desktop app; press **Copy What Changed** in the newest one.

### PKP2NX says that the console refuses the title.

The console takes titles that it did not sign itself only with signature patches,
and they must fit your system version. Add them, restart the console, and press
**Install** again.

### The game shows a gray "?" instead of its icon.

The title was built without an icon. From PKP1.2.3, the desktop app takes the
game's own icon from your dump by itself: unpacking a `.nup` saves it next to
the dump as `icon.jpg`, and an `icon.jpg` you keep beside your dump counts too.
You can also pick any picture yourself (JPG, PNG, WebP, HEIC and more).

1. In the desktop app, click **See Every Step**, then open the **Title
   (NSP)** step. The **Icon:** line shows which icon the title gets.
2. No icon? Click **Choose an Icon…** and pick a picture.
3. Click **Build Again**, then **Copy the Title Only** (or **Copy what
   changed**).
4. On the Switch, open **PKP2NX** in the homebrew menu and press **Install**, or
   install the new NSP from `/switch/pkp2nx/install/` over the old one with your
   NSP installer. Your save is not touched.
5. Clear the icon cache as in the next answer and restart the console.

Deleted the app's work folder? You only need to build the title again: your
Switch keeps the shader pack and movie pack you copied to it before.

### The HOME menu shows an old icon or an old name.

The console keeps old icons and names, even if you delete the title and install
it again. To make it forget them:

1. Start **PKP2NX** from the homebrew menu and open **Something Wrong?**.
2. Under **HOME Menu Icons** press **Check Icons**, and empty the cache.
3. Restart the console.

### What about a TV, with the console in its dock?

Yes, you can play docked. We and a Discord member have both tried it with no issues. The picture is
1280x720 there, too; the console enlarges it for the TV.

### What is the PKP2NX app in the homebrew menu for?

For the settings of your games, which it keeps in `sdmc:/switch/pkp2nx/games/`, and
for updates. You start a game from the home screen, like every other title.

### Is there a desktop app for Windows?

Yes: download `PKP2NX-windows-x86_64.zip` (see the [README](../README.md#getting-started)).
If it gives you trouble, the Linux app in WSL2 is the fallback
([README](../README.md#getting-started)).

### How do I set up Link Play?

Link Play connects consoles in the same home. Do this once on every Switch 1 that joins:

1. On the Switch, open the PKP2NX app and go to **Extras → Link Play Support**.
2. Select **Install**, then restart your console.
3. Start the game and use Link Play as usual.

This installs **ldn_mitm** by spacemeowx2, which comes with PKP2NX. If you already have ldn_mitm and
Link Play works, you do not need to change anything.

### How do I set up Cloud Islands?

Cloud Islands need an island server that you or a friend runs at home (`pkp2nx-cloud-server`, latest
version). When the server is on:

1. On the Switch, open the PKP2NX app and go to **Extras → Cloud Islands → Your Island Server**.
2. Select **Find It for Me**, then select **Use It**.
3. Start the game and open Cloud Islands as usual.

There are no files to copy, and you do not need to restart.

### What are the known issues in PKP1.5, and what is being worked on?

- **Updating From PKP1.4.4 on Windows:** PKP1.4.4 still has the old updater. If a virus scanner holds a
  file, the update can stop halfway. Then download the new app and extract it over the app's folder.
- **Smaller Shader Pack:** If you update on the Switch itself, it can keep the large pack until your
  next update ([why](#can-the-shader-pack-be-smaller)).
- **New Mods:** The mods in the **Testing** tab are new and off by default. Back up your save first.
- **Frame Generation:** It is still experimental and off by default. Buttons react a little later
  while it is on.
- **USB Mouse:** Tried with a Razer Naga Trinity only. Other mice are not tested.
- **Game Version 3.0.1 and Newer:** Not supported yet, and you do not need it. Stay on 3.0.0
  for now. PKP1.4.1 and later already fix the same three game bugs that 3.0.1 does. We are preparing
  PKP2NX for it.

The full list is in the [changelog](../CHANGELOG.md#pkp15). Plans can change before release.

### Where did the Fan option go?

PKP1.4.2 removed it, and your console controls its own fan again. If you had chosen a fan speed, open the
PKP2NX app once after the update.

### Which consoles is PKP2NX tested on?

A Switch V1, a Switch V2, and a Switch Lite, in handheld mode, on firmware 22.5.0 with game version
3.0.0. We and a Discord member have also played docked with no issues. OLED models have the same
chip and memory as the Switch V2, so PKP2NX should run the same there, but we have not tried one.
[How we test](testing.md#how-we-test-a-release) lists our rules, and what we did and did not test
for PKP1.4.1. You can help: pick a test there and send a report, also when everything worked.

### Which upscaling should I choose?

It only matters when **3D Resolution** is below 1280x720, or when **Dynamic Resolution** lowers it.
**SGSR 1** has the sharpest edges. **Bilinear + Sharpening** is the default, and **Catmull-Rom** is
the lightest of the three. Try them and keep the one you like best. All three need a shader pack
built with PKP1.4.1 or later. If the picture does not change, open **See Every Step → Shader Pack** in the
desktop app, select **Build Again**, then **Copy and Install** on the first page.
[What each one costs](settings.md#upscaling).

### Can I use a mouse?

Yes, as an experiment. Put the console in its dock, connect a USB mouse, and detach both Joy-Con.
The mouse then moves the game's pointer. We tried it with a Razer Naga Trinity only, before PKP1.4.4
corrected the aiming. Other mice are not tested, so please tell us how yours works.

### Where is the save editor?

In the PKP2NX app, open **Extras** or **Saves** and choose **PokoHexNX (Beta)**. It backs up your save
first, and at the end it asks if you want to use the edited save. The editor is experimental, so
keep a JKSV backup as well.

### How do I change the loading screen?

In the PKP2NX app, open **Extras** and select **Loading Screen**. Choose **Ditto**,
**Light**, **Dark**, or **Off**.

### The game crashed or looks wrong. How do I report it?

1. In the PKP2NX app, open **Something Wrong?**, then **Troubleshooting**, and turn
   on **Log Detail**.
2. Play until it happens again.
3. Fetch the logs: in the desktop app under **Something Wrong?**, or with
   `sdftp.py pull-logs`.
4. Send `last.log` with your report. Never send game files.

### Can I use PKP2NX for a game I do not own?

No. It is for games you have bought, dumped by yourself, on your own console. You
will find no game files, keys or certificates here, and nobody will tell you where to
download any.
