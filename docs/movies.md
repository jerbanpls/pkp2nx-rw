# Movie guide: get ffmpeg and make the movie pack

Pokopia has two movies that are too big for the Switch 1. The desktop app
shrinks them for you. To do that, it needs a free helper program called
**ffmpeg** on your computer.

You do this **once**. It takes about 5 minutes, plus waiting while the
movies shrink.

There are 3 parts:

1. [Get ffmpeg](#part-1-get-ffmpeg)
2. [Check that the app sees it](#part-2-check-that-the-app-sees-it)
3. [Make the movie pack and copy it](#part-3-make-the-movie-pack-and-copy-it)

If something does not work, see [If something goes wrong](#if-something-goes-wrong).

---

## Part 1: Get ffmpeg

Pick your computer: [Windows](#windows) · [Linux](#linux) · [Mac](#mac)

### Windows

> **PKP1.2.2 and newer: skip this part on Windows.** The Windows app brings
> its own ffmpeg, so there is nothing to install. Go straight to
> [Part 2](#part-2-check-that-the-app-sees-it). The steps below are only for
> older versions, so the easiest fix is to
> [get the newest app](https://pkp2nx.com/install).
> Not sure which version you have? In the app, click **Settings**, then **Open
> Setup**: the line under **Checkout** starts with **Runtime PKP1.**... and the
> version. (Older versions have a **Setup** tab at the top.)

1. **Close the PKP2NX app** if it is open.
2. Click the **Start** button (the Windows logo, bottom left).
3. Type **Terminal**. Click **Terminal** when it shows up.
   (On older Windows, type **PowerShell** and click that instead.)
4. A window with text opens. Copy this line:

   ```
   winget install --id Gyan.FFmpeg -e
   ```

5. Click inside the window, **right-click** to paste it, then press **Enter**.
6. If it asks *"Do you agree to all the source agreements terms?"*, type
   **Y** and press **Enter**.
7. Wait. When it says **Successfully installed**, you are done.
   Close the window.
8. **Open the PKP2NX app again.** Go to [Part 2](#part-2-check-that-the-app-sees-it).

**It says "winget is not recognized"?** Your Windows is missing the
installer helper. Open the **Microsoft Store**, search for
**App Installer**, click **Get** (or **Update**), then start again at step 2.

**Still no luck?** Do it by hand instead:

1. Download this file:
   [ffmpeg-9.1-full_build.zip](https://github.com/GyanD/codexffmpeg/releases/download/9.1/ffmpeg-9.1-full_build.zip)
2. Open your **Downloads** folder. **Right-click** the file and choose
   **Extract All...**, then click **Extract**.
3. Open the new folder. Inside is a folder called `ffmpeg-9.1-full_build`.
   Move that folder to your `C:` drive, and rename it to `ffmpeg`.
   You should now have this file: `C:\ffmpeg\bin\ffmpeg.exe`
4. Click **Start**, type **environment**, and click
   **Edit environment variables for your account**.
5. In the top box, click the line **Path**, then click **Edit...**
6. Click **New**, type `C:\ffmpeg\bin`, then click **OK**, and **OK** again.
7. Open the PKP2NX app again.

### Linux

Open a terminal, copy the line for your system, paste it, and press
**Enter**. Type your password if it asks.

| Your system | Copy this |
|---|---|
| Ubuntu, Linux Mint, Debian, Pop!_OS, or Windows with WSL | `sudo apt install ffmpeg` |
| Fedora | `sudo dnf install ffmpeg-free` |
| Arch, Manjaro, EndeavourOS | `sudo pacman -S ffmpeg` |
| Bazzite | `brew install ffmpeg` |

Then close the PKP2NX app and open it again.

### Mac

1. Open **Terminal** (press **Command + Space**, type **Terminal**, press **Enter**).
2. If you do not have Homebrew yet, copy this, paste it, press **Enter** and
   follow what it says:

   ```
   /bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"
   ```

3. Then copy this, paste it, and press **Enter**:

   ```
   brew install ffmpeg
   ```

4. Close the PKP2NX app and open it again.

---

## Part 2: Check that the app sees it

1. In the PKP2NX app, click **Settings**, then **Open Setup**.
2. Find the part called **Re-encode movies**.
3. The line **ffmpeg with VP9** should say **Ready**.

It says **Not installed**? Click **Refresh**. Still not ready? Close the app
completely and open it again. Still not ready? **Restart your computer**,
then look again.

---

## Part 3: Make the movie pack and copy it

1. On the first page, click **See every step**. (**Prepare** on the first page makes
   the movie pack too, together with everything else. Then you are done here.)
2. Find the step **Movie pack** (it comes right after the shader pack).
3. Click **Re-encode movies**.
4. Wait. This can take a while on slower computers. You can keep using
   your computer.
   - Need to stop? That is fine. Next time the button says **Continue**,
     and it picks up where it stopped.
5. When it is done, the step shows a check mark.
6. Connect your Switch like you always do and click **Copy what changed**.
   The movie pack goes to your Switch with everything else.

That's it. You never have to do this again for this game, unless you dump a
new game update.

---

## If something goes wrong

| What you see | What to do |
|---|---|
| **ffmpeg with VP9: Not installed** | Close the app completely and open it again. Still there? Restart the computer. |
| **"... has no libvpx-vp9 encoder"** | Your ffmpeg is a cut-down one. Install the one from [Part 1](#part-1-get-ffmpeg) above. |
| **"ffprobe not found"** | Only part of ffmpeg is there. On Windows, make sure `C:\ffmpeg\bin` has `ffprobe.exe` too, or use the `winget` way. |
| The re-encode stopped, or the computer turned off | Open the app and click **Continue**. Nothing is lost. |
| Something else | Open an issue on GitHub in the **Issues** tab, and paste what the app says under **Something wrong?**, **Open Activity**. |

ffmpeg is free, open source software made by the FFmpeg project. PKP2NX
does not change it. You only use it on your own computer, with your own
game dump.
