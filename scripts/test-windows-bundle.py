#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Tries the finished Windows zip: first start, tools, movies, USB helper, update."""
import os
import subprocess
import sys
import threading
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bundle_check as bundle  # noqa: E402
import o2n_pe  # noqa: E402
from bundle_check import Wrong, need, need_licences, need_none  # noqa: E402

NAME = "test-windows-bundle"
MINGW = ["MinGW-w64-runtime", "GCC-Runtime-Exception", "winpthreads"]
FFMPEG = ["FFmpeg-LGPL-3.0", "FFmpeg-Windows-sources"]


def say(text):
    print("%s: %s" % (NAME, text))


def try_decoder(room, installed, app):
    """The decoder for Oodle textures is only in builds that were made with it."""
    library = installed.programs / "o2n_ooz.dll"
    if not library.is_file():
        return
    licences = installed.checkout / "build/licenses"
    need_licences(app / "resources/licenses", ["ooz"])
    need_licences(licences, ["ooz"])
    script = "tools/shaders/o2n_shextract.py"
    if (installed.checkout / script).read_bytes() != \
            (installed.checkout / "build/ooz-source" / script).read_bytes():
        raise Wrong("the source given with o2n_ooz.dll is not the installed one: " + script)
    room.run(installed.python, "-I", "-B", "-c",
             "import ctypes, sys; ctypes.CDLL(sys.argv[1]).o2n_ooz", library)


def try_ffmpeg(room, installed, checks):
    """For movies (it writes VP9) and for the icon picker (it reads WebP and HEIC)."""
    folder = installed.programs / "ffmpeg"
    need(folder, "ffmpeg.exe", "ffprobe.exe", "avcodec-63.dll", "avformat-63.dll")
    room.run(folder / "ffprobe.exe", "-version")

    def coders(kind):
        return set(room.run(folder / "ffmpeg.exe", "-hide_banner", "-" + kind).split())

    decoders = coders("decoders")
    lacking = {"libvpx-vp9"} - coders("encoders") | {"webp", "hevc"} - decoders
    if lacking:
        raise Wrong("the bundle's ffmpeg lacks " + ", ".join(sorted(lacking)))
    used = Path(checks["ffmpeg"].get("detail", ""))
    if used.resolve().parent != folder.resolve():
        raise Wrong("doctor uses another ffmpeg than the bundle's: %s" % used)
    say("ffmpeg writes VP9, reads WebP and HEVC; AV1 pictures: %s"
        % ("no" if decoders.isdisjoint(["av1", "libdav1d"]) else "yes"))


def try_update(room, archive, root):
    """The app updates itself with a copy of engine/apply-update.ps1 outside of its
    folder, which it starts before it closes, while it runs in bin. Here the bundle is put over itself."""
    app = root / "bin"
    script = room.folder / "apply-update.ps1"
    script.write_bytes((app / "engine/apply-update.ps1").read_bytes())
    shell = Path(os.environ["SystemRoot"], "System32/WindowsPowerShell/v1.0/powershell.exe")

    def update(zip_file, status):
        # As startDetached in src/gui/appupdate.cpp does it: a console without a window, and an
        # app that still runs for a moment.
        with subprocess.Popen([shell, "-NoProfile", "-Command", "Start-Sleep 2"]) as closing:
            room.run(shell, "-NoProfile", "-ExecutionPolicy", "Bypass", "-WindowStyle", "Hidden",
                     "-File", script, "-AppPid", str(closing.pid), "-Zip", zip_file, "-Root", root,
                     "-NoStart", status=status, inside=app,
                     flags=subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP)

    def files():
        # Not the script's own two folders.
        return {path.relative_to(root) for path in root.rglob("*")
                if not path.relative_to(root).parts[0].startswith(".pkp2nx-")}

    # Portable mode: the player's data is inside the app's folder. The mark for it
    # is an empty file.
    (app / "portable.txt").touch()
    (app / "data").mkdir(exist_ok=True)
    (app / "data/mine.txt").write_text("a player's file")
    update(archive, 0)
    need(app, "pkp2nx-gui.exe", "engine/o2n_fetch.py", "data/mine.txt")
    need(root / ".pkp2nx-previous/bin", "pkp2nx-gui.exe")
    if not (app / "portable.txt").exists() or \
            (app / "data/mine.txt").read_text() != "a player's file":
        raise Wrong("an update loses the data of portable mode")

    # The PC went off in the middle of an update: the data is only in the folder of the old version.
    previous = root / ".pkp2nx-previous/bin"
    for name in "data", "portable.txt":
        (app / name).rename(previous / name)
    update(archive, 0)
    if not (app / "portable.txt").exists() or \
            (app / "data/mine.txt").read_text() != "a player's file":
        raise Wrong("the update after one that was cut off loses the data of portable mode")
    # The same, and the app has made new data since: both stay.
    (previous / "data").mkdir()
    (previous / "data/older.txt").touch()
    update(archive, 0)
    need(app, "data/mine.txt")
    if len(list(root.glob(".pkp2nx-previous-kept-*/bin/data/older.txt"))) != 1:
        raise Wrong("an update removes the only copy of older portable data")

    before, useless = files(), room.folder / "useless.zip"
    with zipfile.ZipFile(useless, "w") as made:
        made.writestr("readme.txt", "This is no PKP2NX.")
    update(useless, 1)
    if files() != before:
        raise Wrong("an update with a wrong zip changes the app: %s" % (files() ^ before))

    # A virus scanner has a file open: for a moment, then for longer than the update waits.
    held = next(path for path in sorted((root / "share").rglob("*")) if path.is_file())
    with open(held, "rb") as scanned:
        threading.Timer(10, scanned.close).start()
        update(archive, 0)
    if files() != before:
        raise Wrong("an update that waits for a file changes the app: %s" % (files() ^ before))
    with open(held, "rb"):
        update(archive, 1)
    if files() != before:
        raise Wrong("an update that gives up damages the app: %s" % (files() ^ before))
    say("an update keeps the player's data, waits for a file in use, and changes nothing when it fails")


def test(archive, folder):
    root = folder / "app"
    # With the checks that a player's download gets.
    with bundle.o2n_fetch.Archive(archive) as packed:
        packed.put_into(root, packed.contents())
    app, payload = root / "bin", root / "share/ounce2nx/payload"
    need(app, "pkp2nx-gui.exe", "engine/o2n_fetch.py", "engine/apply-update.ps1")
    licences = app / "resources/licenses"
    need_licences(licences, bundle.APP_LICENCES + MINGW + FFMPEG)
    need_none(licences, "SDL2-wayland-protocols.txt", "type2-runtime.txt", "libfuse.txt")
    count = o2n_pe.validate(o2n_pe.tree_files(root), [(payload / "python").relative_to(root).as_posix()])
    say("%d files of the app and its Python need no DLL that is not there" % count)

    home = folder / "home"
    room = bundle.Room(
        folder, str(Path(os.environ["SystemRoot"], "System32")), USERPROFILE=str(home),
        APPDATA=str(home / "roaming"), LOCALAPPDATA=str(home / "local"), TEMP=str(folder), TMP=str(folder))
    installed = bundle.Installed(room, payload, payload / "python/python.exe", app / "engine",
                                 home / "local/Ounce2NX")
    need_licences(installed.checkout / "build/licenses", MINGW[:1] + FFMPEG)
    count = o2n_pe.validate(o2n_pe.tree_files(installed.checkout))
    say("nor do %d files of the installed tools" % count)

    helper = installed.program("o2n-mtp")
    o2n_pe.validate([(helper.name, helper)])  # alone: not even one beside it
    checks = installed.checks("usb", "ffmpeg")
    room.run(helper, "storages")
    say("the USB helper reaches Windows' device service")
    try_decoder(room, installed, app)
    try_ffmpeg(room, installed, checks)
    installed.try_shader_tools()
    installed.try_title_tools()
    installed.try_lsfg_tools()
    try_update(room, archive, root)


if __name__ == "__main__":
    bundle.main(NAME, __doc__, None if os.name == "nt" else "this needs Windows", test)
