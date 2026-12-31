# Notes for Windows, Linux, and Mac

How to start the desktop app on each system. The steps after that are in the
[Quick Start](../README.md#quick-start).

## Windows Notes

1. Download `PKP2NX-windows-x86_64.zip` from [Releases](../../../releases) and
   extract it to a simple ASCII-only path (for example `C:\PKP2NX`, avoiding
   spaces or non-ASCII characters in the path).
2. Run `bin\pkp2nx-gui.exe`. If Windows Defender SmartScreen warns about
   an unsigned app, click **More info** -> **Run anyway**.
3. Under **Connection**, use **Wi-Fi (FTP)**, a **USB Cable**, or an **SD Card Folder**.

## Windows Through WSL2 (Fallback)

If the Windows app gives you trouble, run the Linux AppImage in WSL2 with
Ubuntu instead.

- The window needs the OpenGL drivers:
  `sudo apt install libgl1-mesa-dri`
- File dialogs need zenity: `sudo apt install zenity`. Without it, you type
  the path. A Windows path like `D:\switch\prod.keys` works too.
- Movie re-encoding needs ffmpeg: `sudo apt install ffmpeg` ([movie guide](movies.md))
- WSL2 gets half of your PC's memory. If a shader pack build runs out of
  memory, give WSL2 more in WSL Settings and restart it with
  `wsl --shutdown`.
- Keep your dump in the Linux file system, for example in your home folder.
  Reading from `/mnt/c` is slow.
- USB copying is tested on Linux, not in WSL2.

## Linux Notes

Make the AppImage runnable once, then start it:

```bash
chmod +x PKP2NX-x86_64.AppImage
./PKP2NX-x86_64.AppImage
```

## macOS (Apple Silicon) Notes

> Requires an Apple silicon Mac (arm64) on macOS 13 or newer. The Mac download
> can arrive a little after the Windows and Linux files, when GitHub has no Mac
> build machine free. Nobody has reported on a real Mac yet: reports are welcome.

1. Download `PKP2NX-macos-arm64.zip` from [Releases](../../../releases) and unzip
   it (put `PKP2NX.app` into `~/Downloads` or `/Applications`).
2. Because the app uses ad-hoc signing only, clear macOS quarantine once in
   Terminal before opening it the first time:

   ```bash
   xattr -cr ~/Downloads/PKP2NX.app
   ```

   *(If you moved `PKP2NX.app` to `/Applications`, run
   `xattr -cr /Applications/PKP2NX.app` instead.)*
3. Open `PKP2NX.app`. Under **Connection**, use **Wi-Fi (FTP)** or an
   **SD Card Folder** (macOS has no built-in MTP driver for USB copying).
