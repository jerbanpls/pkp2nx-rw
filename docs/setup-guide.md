# Complete Beginner Setup Guide (Start to Finish)

This guide walks you through everything from a blank setup to playing Switch 2
games natively on your Switch 1, with zero guesswork.

---

## Verified Reference Setup (What This Was Tested On)

If you want a known-good starting point, here is the exact stack tested on
real Switch 1 hardware. Both test consoles ran this same set.

**Requirements:**
- **Every Switch that plays together must run the same matching set: the same
  firmware, Atmosphère, Hekate and (if you overclock) Horizon OC.** Testing with
  one console on an older Atmosphère / Horizon OC pairing gave problems that went
  away once both ran the same versions.
- **Atmosphère, `fusee.bin`, `package3`, signature patches and every `.kip`
  (including `hoc.kip`) must come from matching releases.**
- **Link Play co-op requires `ldn_mitm` on every Switch that joins.**
- **Cloud Islands requires your own `pkp2nx-cloud-server` on your home network,
  its `ca.der` on each Switch, and the NPLN host lines above
  `127.0.0.1 *nintendo*`.**
- **You must own the game and use your own dump and your own `prod.keys`.**

| Component | Tested Version / Choice | Notes |
|---|---|---|
| **Consoles** | Switch V1 (Erista) & Switch Lite (Mariko) | Both on emuMMC, **both on the identical set below** |
| **System Firmware** | HOS **22.5.0** | Use matching Atmosphère + sigpatches for your firmware |
| **Bootloader & CFW** | **Hekate 6.5.6** + **Atmosphère 1.12.3** (`fusee.bin` `1.12.3`) | Always match `package3`, `fusee.bin`, and any `.kip` modules to the same Atmosphère release |
| **Overclocking (optional)** | **Horizon OC 2.6.2** (`hoc.kip`) | Optional, not required to boot; helps hold 30 fps smoothly in demanding titles like Pokopia `3.0.0` |
| **NSP Installer (optional)** | DBI (or any title installer) | The PKP2NX app on the Switch installs the title it got from your PC; an installer is the other way |
| **File Transfer** | `sys-ftpd-light` (Wi-Fi FTP), USB, or SD card reader | Wi-Fi FTP lets the PKP2NX desktop app copy files straight to your SD card |
| **PC Operating System** | Windows x64, Linux, or macOS Apple silicon (experimental); on Windows, WSL2 Ubuntu is the fallback | Builds the `.nsp` and translates GPU shaders on your PC |

---

## What You Need vs. What You Do NOT Need

Keep your Switch SD card clean. Extra background sysmodules use Switch memory
and can cause boot crashes if they are outdated.

| Item | Status | Purpose |
|---|---|---|
| **Atmosphère + Signature Patches** | **Required** | Needed to launch homebrew and install unsigned `.nsp` titles you built |
| **`/atmosphere/hosts/emummc.txt`** | **Required** | Blocks official Nintendo servers (`127.0.0.1 *nintendo*`) on emuMMC |
| **Your own `prod.keys`** | **Required (PC only)** | Used locally on your PC to pack the `.nsp`; never copied to the Switch or shared |
| **Your own Game Dump** | **Required (PC only)** | A `.nup` file or `exefs/` + `romfs/` (plus optional `aoc/` DLC) from a game you own |
| **Horizon OC (`hoc.kip`)** | **Optional** | Smooths out frame rate in heavy Switch 2 games |
| **`ldn_mitm` sysmodule** (`4200000000000010`) | **Required for Link Play** | Link Play co-op was tested only through `ldn_mitm` over home Wi-Fi; local wireless without it is untested. Not needed for solo play |
| **Private Cloud Islands Server** | **Optional (Cloud only)** | Self-hosted LAN Docker container (`pkp2nx-cloud-server`) + `cloud_ca.der` on SD card |
| **`ffmpeg` on PC** | **Needed for Pokopia's movies** | Re-encodes videos faster than 30 fps or larger than 720p (Pokopia has two). How to get it: [movie guide](movies.md). On Windows, PKP1.2.2 and newer bring their own: skip this there |
| **`emuiibo`, `MissionControl`, `sys-con`, extra overlays** | **NOT Needed** | Safe to disable or remove; this frees RAM and avoids `boot2` crashes |

---

## Part 1: Prepare Your Switch SD Card (Once)

1. **Match your CFW files:** Make sure your SD card runs a matching set of
   Hekate, Atmosphère, `bootloader/payloads/fusee.bin`, and signature patches.
   If you use **Horizon OC**, make sure `hoc.kip` and `exosphere.bin` match
   your exact Atmosphère version (a mismatch causes a `2444-0002` / `boot2`
   panic at startup).
2. **Verify Nintendo servers stay blocked:** Open `/atmosphere/hosts/emummc.txt`
   on your SD card and confirm these lines exist at the bottom:
   ```text
   127.0.0.1 *nintendo*
   127.0.0.1 *nintendowifi*
   127.0.0.1 *nintendoswitch*
   ```
3. **Only if you want Link Play co-op:** Install `ldn_mitm` on every Switch that
   joins, so `/atmosphere/contents/4200000000000010/flags/boot2.flag` exists on
   each SD card.

---

## Part 2: Build the Game on Your PC

1. **Start the PKP2NX Desktop App** (`PKP2NX-x86_64.AppImage` on Linux/WSL2,
   `bin\pkp2nx-gui.exe` from `PKP2NX-windows-x86_64.zip` on Windows
   [extracted to an ASCII path like `C:\PKP2NX`], `PKP2NX.app` from `PKP2NX-macos-arm64.zip` on an Apple silicon Mac
   [experimental; run `xattr -cr ~/Downloads/PKP2NX.app` in
   Terminal first], or `build/gui/pkp2nx-gui` built from source).
2. **Open the `Setup` tab (top bar):**
   - Pick your `prod.keys` file (or place it at `~/.switch/prod.keys`).
   - Wait until **This computer** says **Everything needed is here**. What is
     missing is listed there with what to do. (The Switch's address counts too:
     that is the next step.)
   - The page shows only what you need. **Dev** at the top right shows every
     part the app checks.
3. **Open the `Console` tab (top bar):**
   - Pick how to reach your Switch: **FTP** (start your FTP app on the Switch and
     enter its IP + port, usually `5000`), **USB** (Linux and Windows; macOS
     uses FTP or an SD Card Folder), or **SD Card Folder**.
   - Click **Test the connection** to confirm your PC sees the Switch.
   - Click **Copy Settings and Rescue** so `PKP2NX` (`PKP2NX.nro`) is placed at
     `/switch/pkp2nx/PKP2NX.nro` on your SD card.
4. **Open the `Dump` tab (top bar):**
   - Click your game (for example, **Pokopia**).
   - **Step 1: Game dump.** Choose your `.nup` file (**Extract a NUP…**) or
     select your existing dump folder (`exefs/` + `romfs/`).
   - **Step 2: Title (NSP).** Click **Build the title**.
   - **Step 3: Shader pack.** Click **Build the pack**. (First-time shader
     translation takes a few minutes on your PC; you can stop and continue anytime.)
   - **Step 4: Movie pack.** Click **Re-encode movies**. It needs `ffmpeg`
     first: the [movie guide](movies.md) shows how, step by step. (On Windows,
     PKP1.2.2 and newer bring their own ffmpeg: skip getting it.)
   - **Step 5: Copy to the console.** Click **Copy what changed** to send the
     `.nsp`, game files, shader pack, and movie pack to your Switch.

---

## Part 3: Install & Play on Your Switch

1. On your Switch, open the **Homebrew Menu** (`hbmenu`), then **PKP2NX**.
2. Press **Install** on the first page, and wait until it says that the game is on
   the HOME Menu. (The other way: open your NSP installer, such as **DBI** ->
   *Browse SD Card*, and install `/switch/pkp2nx/install/<GameName>.nsp`.)
3. Return to the HOME menu and launch the game like any normal Switch title.
4. **To adjust resolution, FPS limit, or event clocks:** Open **Homebrew Menu**
   (`hbmenu`) -> launch **PKP2NX**. Use `L` and `R` bumpers to switch between
   games, `System`, and `About`, then relaunch the game for changes to apply.

---

## Part 4 (Optional): Local Co-op & Self-Hosted Cloud Islands

- **Local Co-op (`Link Play`):** Enable `ldn_mitm` on both Switches, ensure both
  consoles are on the same home Wi-Fi network, and launch the game. No external
  server is needed. (Tested this way only; local wireless without `ldn_mitm`
  is untested.) Every console that plays together needs the title built by
  the same PKP2NX release line: titles built before the Link Play network id
  change (see CHANGELOG.md, PKP1.4-pre1) do not see titles built after it.
- **Private Cloud Islands:** Run `pkp2nx-cloud-server` on Docker or Unraid on
  your home network, copy `/certs/ca.der` to `sdmc:/switch/pkp2nx/cloud_ca.der`,
  and add the explicit NPLN lines **above** `127.0.0.1 *nintendo*` in
  `/atmosphere/hosts/emummc.txt`. Full instructions: [cloud-islands.md](cloud-islands.md).

---

## Quick Troubleshooting

- **Black screen on game launch:** The shader pack was not built or copied yet.
  Run **Build the pack** -> **Copy what changed** in the desktop app.
- **Wrong icon or title name on HOME menu:** Open **PKP2NX** in Homebrew Menu ->
  `System` -> **Check icons** -> clear the cache and reboot your Switch.
- **Atmosphère fatal crash in `boot2` right after updating:** Remove old
  `.kip` modules or mismatched `fusee.bin` / `hoc.kip` files so every CFW
  component comes from the same Atmosphère release.
- **Error `2123-0011` in Cloud Islands:** Make sure `cloud_ca.der` is at
  `sdmc:/switch/pkp2nx/cloud_ca.der` and your NPLN host lines in
  `/atmosphere/hosts/emummc.txt` sit **above** `127.0.0.1 *nintendo*`.
- **Something crashes or won't connect:** Open **PKP2NX** in Homebrew Menu ->
  set **Log detail** to **Normal** -> trigger the issue -> use **Console -> Fetch logs**
  in the desktop app and inspect `last.log`.
