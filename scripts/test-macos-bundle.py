#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Tries the finished Mac zip: signature, first start, tools."""
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bundle_check as bundle  # noqa: E402
import toolkit_libs  # noqa: E402
from bundle_check import need, need_licences, need_none  # noqa: E402

NAME = "test-macos-bundle"


def check_programs(folder, what):
    programs = toolkit_libs.macos_programs(folder)
    toolkit_libs.check_macos(programs)
    print("%s: %d programs of the %s need nothing that macOS lacks" % (NAME, len(programs), what))


def test(archive, folder):
    # As the README tells the player: unpack, then take off macOS's download mark.
    subprocess.run(["unzip", "-q", str(archive), "-d", str(folder / "app")], check=True)
    app = folder / "app/PKP2NX.app"
    subprocess.run(["xattr", "-cr", str(app)], check=True)
    subprocess.run(["codesign", "--verify", "--deep", "--strict", str(app)], check=True)

    resources = app / "Contents/Resources"
    need(app / "Contents", "Info.plist", "MacOS/pkp2nx-gui")
    need(resources, "engine/o2n_fetch.py", "engine/apply-update.sh")
    licences = resources / "resources/licenses"
    need_licences(licences, bundle.APP_LICENCES)
    need_none(licences, "SDL2-wayland-protocols.txt", "type2-runtime.txt", "libfuse.txt",
              "MinGW-w64-runtime.txt")
    check_programs(app, "app and its Python")

    room = bundle.Room(folder, "/usr/bin:/bin:/usr/sbin:/sbin", TMPDIR=str(folder))
    payload = resources / "share/ounce2nx/payload"
    installed = bundle.Installed(room, payload, payload / "python/bin/python3", resources / "engine",
                                 room.home / "Library/Application Support/Ounce2NX")
    check_programs(installed.checkout, "installed tools")
    installed.checks()
    installed.try_shader_tools()
    installed.try_title_tools()
    installed.try_lsfg_tools()


if __name__ == "__main__":
    bundle.main(NAME, __doc__, None if sys.platform == "darwin" else "this needs a Mac", test)
