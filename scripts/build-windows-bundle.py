#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Makes PKP2NX-windows-x86_64.zip: the desktop app with all it needs, to unpack and start."""
import os
import platform
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bundle_parts as parts  # noqa: E402
import o2n_pe  # noqa: E402

NAME = "build-windows-bundle"
PYTHON_SHA256 = "1f2ab53880fc67ea323398c6388e05af28addc99a8e389209f08a51fdff4b149"
# python/Scripts has starters with the folder they were built in; "python -m pip" works.
NOT_NEEDED = ("tcl", "Scripts", "Lib/tkinter", "Lib/idlelib", "Lib/turtledemo", "Lib/turtle.py",
              "DLLs/_tkinter.pyd", "DLLs/tcl86t.dll", "DLLs/tk86t.dll")
USB_HELPER = "external/bin/o2n-mtp.exe"
README = r"""Extract this ZIP and open bin\pkp2nx-gui.exe.
The first start puts the tools and Python that are in here into your user data
folder, unless you already use a checkout of your own. To change from that one to
these tools later: Settings, Open Setup, then Use it under This app's version.
To keep settings and data next to the program instead (portable mode), create an
empty file portable.txt beside pkp2nx-gui.exe: they go into the folder data there.
O2N_DATA_DIR can name another place.
The licenses are in bin\resources\licenses.
"""


def check_toolkit(toolkit):
    with zipfile.ZipFile(toolkit.zip) as archive:
        files = [(name, zipfile.Path(archive, name)) for name in archive.namelist()
                 if not name.endswith("/")]
        o2n_pe.validate(files)
        helper = [file for file in files if file[0] == USB_HELPER]
        if not helper or USB_HELPER not in toolkit.manifest["files"]:
            raise ValueError("the Windows toolkit has no " + USB_HELPER)
        # Alone too: it has to start without the DLLs that lie beside it.
        o2n_pe.validate(helper)


def write_zip(folder, path):
    part = path.with_name(path.name + ".part")
    try:
        with zipfile.ZipFile(part, "w", zipfile.ZIP_DEFLATED) as archive:
            for file in sorted(folder.rglob("*")):
                if file.is_file():
                    archive.write(file, file.relative_to(folder).as_posix())
        part.replace(path)
    finally:
        part.unlink(missing_ok=True)


def build(toolkit_folder, out, tree, work):
    source = parts.Source("windows", tree)
    if note := source.note():
        print("%s: %s" % (NAME, note), file=sys.stderr)
    toolkit = parts.Toolkit(toolkit_folder, "windows", "x86_64", source.commit)
    check_toolkit(toolkit)
    program = parts.ROOT / "build/gui/pkp2nx-gui.exe"
    if "sdl2.dll" in o2n_pe.imports(program):
        raise ValueError("the app needs an SDL2.dll: build it with O2N_GUI_SYSTEM_SDL2=OFF")

    app, payload = work / "bin", work / "share/ounce2nx/payload"
    payload.mkdir(parents=True)
    parts.add_app(program, app, app / "resources", app / "engine", "apply-update.ps1")
    python = parts.add_python(
        payload, parts.python_archive("x86_64-pc-windows-msvc", PYTHON_SHA256), "python.exe", NOT_NEEDED)
    parts.add_licences(app / "resources", python, "windows-mingw", "bundled-sdl2",
                       "windows-switch-tools", "windows-mtp", "windows-ffmpeg", "windows-bundle")
    o2n_pe.validate(o2n_pe.tree_files(work), [python.relative_to(work).as_posix()])
    parts.add_payload(payload, source, toolkit, "win-x64")
    parts.write_text(work / "README.txt", README)
    made = out / "PKP2NX-windows-x86_64.zip"
    write_zip(work, made)
    return made


if __name__ == "__main__":
    right = os.name == "nt" and platform.machine().lower() in ("amd64", "x86_64")
    parts.main(NAME, __doc__, None if right else "this needs Windows on x86-64", build)
