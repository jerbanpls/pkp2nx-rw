#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Makes PKP2NX-macos-arm64.zip: PKP2NX.app for Macs with Apple silicon, with all it needs."""
import platform
import plistlib
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bundle_parts as parts  # noqa: E402
import toolkit_libs  # noqa: E402

NAME = "build-macos-bundle"
PYTHON_SHA256 = "353d5f1b4fd2715e7053f12f068435d5bbad16b91e057006b5d01e0925709a7e"
NOT_NEEDED = tuple("lib/" + name for name in (
    "tcl", "tk", "itcl", "thread", "libtcl", "libtk", "python3.12/tkinter", "python3.12/idlelib",
    "python3.12/turtledemo", "python3.12/turtle.py", "python3.12/lib-dynload/_dbm",
    "python3.12/lib-dynload/_tkinter")) + ("bin/idle3",)
# The shader translator is a .NET program: it writes machine code while it runs.
TRANSLATOR = "o2n_xlate"
MAY_WRITE_CODE = {"com.apple.security.cs.allow-jit": True,
                  "com.apple.security.cs.allow-unsigned-executable-memory": True}
README = """Drag PKP2NX.app to Applications (or unzip it in Downloads).
We have no Apple Developer ID, so macOS blocks the app until you run this once in
Terminal:
  xattr -cr ~/Downloads/PKP2NX.app
(If you moved the app: xattr -cr /Applications/PKP2NX.app)

The first start puts the tools and Python that are in the app into
~/Library/Application Support/Ounce2NX, unless you already use a checkout of your own.
Copying over USB (MTP) does not work from a Mac: copy over Wi-Fi (FTP), or put the
SD card into the Mac.
For portable mode, create an empty file portable.txt beside PKP2NX.app.
The licences are in PKP2NX.app/Contents/Resources/resources/licenses.
"""


def run(*command):
    subprocess.run([str(word) for word in command], check=True, stdout=subprocess.DEVNULL)


def add_icon(resources, work):
    """The app's icon in the sizes that macOS asks for. False: a Mac without the tools."""
    picture = parts.ROOT / "src/settings/res/img/o2n_icon.png"
    if not (picture.is_file() and shutil.which("sips") and shutil.which("iconutil")):
        return False
    sizes = work / "pkp2nx.iconset"
    sizes.mkdir()
    for points in 16, 32, 128, 256, 512:
        for suffix, pixels in ("", points), ("@2x", 2 * points):
            if pixels <= 512:
                run("sips", "-z", pixels, pixels, picture,
                    "--out", sizes / ("icon_%dx%d%s.png" % (points, points, suffix)))
    run("iconutil", "-c", "icns", sizes, "-o", resources / "pkp2nx.icns")
    return True


def add_info(contents, icon):
    header = (parts.ROOT / "include/o2n/version.h").read_text(encoding="utf-8")
    version = re.search(r'\bO2N_VERSION\s+"([^"]+)"', header)
    if not version:
        raise ValueError("include/o2n/version.h names no O2N_VERSION")
    info = {
        "CFBundleName": "PKP2NX", "CFBundleDisplayName": "PKP2NX",
        "CFBundleIdentifier": "org.pkp2nx.desktop", "CFBundlePackageType": "APPL",
        "CFBundleExecutable": "pkp2nx-gui", "CFBundleVersion": version.group(1),
        # Only digits and dots are allowed in this one.
        "CFBundleShortVersionString": re.sub(r"[^\d.]", "", version.group(1)).strip(".") or "1.0",
        "LSMinimumSystemVersion": "13.0", "NSHighResolutionCapable": True}
    if icon:
        info["CFBundleIconFile"] = "pkp2nx"
    (contents / "Info.plist").write_bytes(plistlib.dumps(info))


def sign(app, work):
    """Signs without an identity ("-"), which Apple silicon asks for before it starts
    anything: first the programs inside, then the app around them."""
    allowed = work / "translator.plist"
    allowed.write_bytes(plistlib.dumps(MAY_WRITE_CODE))
    codesign = ["codesign", "--force", "--timestamp=none", "--sign", "-"]
    for _name, program in toolkit_libs.macos_programs(app / "Contents/Resources"):
        run(*codesign, *(["--entitlements", allowed] if program.name == TRANSLATOR else []), program)
    run(*codesign, "--deep", app)
    run("codesign", "--verify", "--deep", "--strict", app)


def build(toolkit_folder, out, tree, work):
    source = parts.Source("macos", tree)
    if note := source.note():
        print("%s: %s" % (NAME, note), file=sys.stderr)
    toolkit = parts.Toolkit(toolkit_folder, "macos", "arm64", source.commit)
    program = parts.ROOT / "build/gui/pkp2nx-gui"
    if not program.is_file():
        raise ValueError("build/gui/pkp2nx-gui is missing (scripts/build-gui.sh)")

    packed = work / "packed"
    app = packed / "PKP2NX.app"
    contents, resources = app / "Contents", app / "Contents/Resources"
    payload = resources / "share/ounce2nx/payload"
    payload.mkdir(parents=True)
    parts.add_app(program, contents / "MacOS", resources / "resources", resources / "engine",
                  "apply-update.sh")
    python = parts.add_python(
        payload, parts.python_archive("aarch64-apple-darwin", PYTHON_SHA256), "bin/python3", NOT_NEEDED)
    parts.add_licences(resources / "resources", python, "bundled-sdl2", "macos-switch-tools", "macos-bundle")
    parts.add_payload(payload, source, toolkit, "macos-arm64")
    add_info(contents, add_icon(resources, work))
    programs = toolkit_libs.macos_programs(app)
    toolkit_libs.check_macos(programs)
    print("%s: %d programs need nothing that macOS lacks" % (NAME, len(programs)))
    sign(app, work)
    parts.write_text(packed / "README.txt", README)

    # zip, not Python's zipfile: the app has links and programs in it.
    made = out / "PKP2NX-macos-arm64.zip"
    part = out / "PKP2NX-macos-arm64.part.zip"
    part.unlink(missing_ok=True)
    subprocess.run(["zip", "-rqy", str(part), *sorted(p.name for p in packed.iterdir())],
                   cwd=packed, check=True)
    part.replace(made)
    return made


if __name__ == "__main__":
    right = sys.platform == "darwin" and platform.machine() == "arm64"
    parts.main(NAME, __doc__, None if right else "this needs a Mac with Apple silicon", build)
