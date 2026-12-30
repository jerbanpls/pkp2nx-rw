#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Fills a folder with the licence texts that belong to a build.

usage: scripts/collect-licenses.py BUILD... --out DIR [--gui-build DIR] [--python-dir DIR]
       scripts/collect-licenses.py --check-runtime-map MAP

BUILD is one or more of:

  settings, runtime    the two Switch programs, PKP2NX.nro and pkp2nx-game.nso
  settings-switch      what PKP2NX.nro has besides, but not its desktop build
  gui                  the desktop app
  tools                the toolkit: hacBrewPack, npdmtool, nacptool, uam and
                       the shader translator
  appimage             what an AppImage has besides: SDL2, Python, its own
                       runtime. --gui-build names the app's build folder,
                       where SDL2's Wayland code is
  bundled-sdl2         SDL2 inside the Windows or macOS app
  windows-mingw        MinGW-w64's and GCC's libraries inside Windows programs
  windows-switch-tools, macos-switch-tools
                       npdmtool and nacptool as built there
  windows-mtp          the USB helper for Windows
  windows-ffmpeg       FFmpeg for Windows
  windows-bundle, macos-bundle
                       Python in these two bundles, found in --python-dir

What each of them contains is listed in scripts/licences.ini. DIR gets the
texts and README.txt, an index with the version, licence and source of every
part (docs/licences.md says where it is in each build). A text that is missing
stops the script, as does a part that has none listed.

--check-runtime-map looks through the runtime's link map for libraries that
are not listed.
"""
import functools
import os
import re
import shutil
import subprocess
import sys
from collections import namedtuple
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PARTS_FILE = ROOT / "scripts" / "licences.ini"
TEXTS = ROOT / "third_party" / "licenses"
BUILDS = {
    "settings", "settings-switch", "runtime", "gui", "tools", "appimage", "bundled-sdl2",
    "windows-mingw", "windows-switch-tools", "windows-mtp", "windows-ffmpeg", "windows-bundle",
    "macos-switch-tools", "macos-bundle", "phone",
}
WAYLAND = "{wayland}"  # a text made here instead of copied


def die(msg):
    sys.exit("collect-licenses: " + msg)


def lines_of(path):
    return path.read_bytes().splitlines(keepends=True)


# --- the list of parts ---

Part = namedtuple("Part", "name version licence source builds texts note")


def read_parts():
    """The Parts of licences.ini, in its order."""
    parts, keys = [], {}
    for number, line in enumerate(PARTS_FILE.read_text(encoding="utf-8").splitlines(), 1):
        if not line or line[0] == "#":
            continue
        if line[0] == "[" and line[-1] == "]":
            keys = {"name": line[1:-1], "version": "", "licence": "", "source": "", "note": "",
                    "builds": (), "texts": {}}
            parts.append(keys)
            continue
        key, equals, value = (piece.strip() for piece in line.partition("="))
        if key == "text":
            name, _, file = value.partition(" < ")
            keys["texts"][name] = file
        elif key == "in":
            keys["builds"] = tuple(value.split())
            if not BUILDS.issuperset(keys["builds"]):
                die("licences.ini line %d names an unknown build" % number)
        elif equals and key in keys:
            keys[key] = value
        else:
            die("licences.ini line %d is not understood" % number)
    return [Part(**keys) for keys in parts]


def said_by(*command):
    """What a program prints; "" if it fails or is not there."""
    try:
        done = subprocess.run(command, capture_output=True, text=True)
    except OSError:
        return ""
    return "" if done.returncode else done.stdout.strip()


def newlib_version():
    home = Path(os.environ.get("DEVKITPRO", "/opt/devkitpro"), "devkitA64")
    try:
        header = (home / "aarch64-none-elf" / "include" / "_newlib_version.h").read_text()
    except OSError:
        header = ""
    number = re.search(r'_NEWLIB_VERSION\s+"([^"]+)"', header)
    return number.group(1) if number else "devkitA64's"


def look_up(version):
    """A part's version as the index shows it."""
    where, _, what = version.partition(":")
    if version == "newlib":
        return newlib_version() + " (devkitA64)"
    if where == "git":
        commit = said_by("git", "-C", str(ROOT / what), "rev-parse", "HEAD")
        return "commit " + commit[:12] if commit else "its checkout"
    if where == "pacman":
        found = said_by("dkp-pacman", "-Q", what) or said_by("pacman", "-Q", what)
        return found.split()[-1] + " (devkitPro)" if found else "devkitPro's"
    return version


# --- checks: does the list still match what is built? ---

# Some texts are lines cut out of a source file (third_party/licenses/
# README.md): text, file, first line, last line. After an update of that file
# they may stand elsewhere, or say something else.
_EXTERN = "external/borealis/library/lib/extern/"
CUT_OUT = (
    ("libretro-common.txt", _EXTERN + "libretro-common/compat/compat_strl.c", 1, 21),
    ("stb.txt", "external/borealis/library/include/borealis/extern/nanovg/stb_image.h", 7945, 7984),
    ("stb.txt", "third_party/stb/stb_image.h", 7772, 7811),
    ("stb.txt", "third_party/stb/stb_image_write.h", 1892, 1931),
    ("SDL2-libm.txt", _EXTERN + "SDL/src/libm/e_pow.c", 1, 9),
    ("SDL2-qsort.txt", _EXTERN + "SDL/src/stdlib/SDL_qsort.c", 112, 133),
    ("hacBrewPack-ConvertUTF.txt", "external/hacBrewPack-src/src/ConvertUTF.c", 1, 21),
    ("SPIRV-Khronos.txt", "third_party/ryujinx-shader/src/Spv.Generator/spirv.cs", 1, 23),
)


def check_cut_out():
    """Compares each of CUT_OUT whose source file is here."""
    for text, file, first, last in CUT_OUT:
        source = ROOT / file
        if source.is_file() and lines_of(source)[first - 1:last] != lines_of(TEXTS / text):
            die("%s is not what lines %d to %d of %s say now. Cut it out again, and correct CUT_OUT"
                % (text, first, last, file))


# What may be in external/xlate. The translator and the packages it uses,
# each a part of the list:
TRANSLATOR = """
    o2n_xlate o2n_xlate.exe o2n_xlate.dll o2n_xlate.deps.json o2n_xlate.runtimeconfig.json
    Ryujinx.Graphics.Shader.dll Ryujinx.Common.dll Spv.Generator.dll Gommon.dll Humanizer.dll
    Humanizer.resources.dll MsgPack.dll Microsoft.IO.RecyclableMemoryStream.dll
    dotnet-LICENSE.txt dotnet-ThirdPartyNotices.txt .o2n-stamp o2n_xlate.source
""".split()
# .NET itself, whose notices are one text. Its libraries have "lib" in front
# on Linux and macOS.
DOTNET_FILES = """
    clretwrc.dll mscorrc.dll msquic.dll libdbgshim.dylib libcoreclrtraceptprovider.dylib
""".split()
DOTNET_NAMES = (
    "System.", "Microsoft.", "mscorlib.", "netstandard.", "WindowsBase.", "coreclr.", "clrjit.",
    "clrgc", "hostfxr.", "hostpolicy.", "mscordaccore", "mscordbi.", "createdump")


def _known_to_translator(name):
    return (name in TRANSLATOR or name in DOTNET_FILES or name.endswith(".pdb")
            or name.removeprefix("lib").startswith(DOTNET_NAMES))


def check_translator():
    names = {name for _dir, _dirs, files in os.walk(ROOT / "external" / "xlate") for name in files}
    unknown = sorted(name for name in names if not _known_to_translator(name))
    if unknown:
        die("external/xlate has files that no part in licences.ini stands for: %s"
            % ", ".join(unknown[:8]))


# The libraries the runtime may be linked with, by the part they belong to.
RUNTIME_LIBRARIES = {
    "libvpx": ["libo2nvpx.a"],
    "Zstandard": ["libzstd.a"],
    "deko3d": ["libdeko3d.a"],
    "libnx": ["libnx.a"],
    "newlib": ["libg.a", "libc.a", "libm.a", "libsysbase.a"],
    "GCC": ["libgcc.a", "libstdc++.a", "libsupc++.a"],
}


def check_runtime_map(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            linked = {os.path.basename(library) for library in re.findall(r"(\S+\.a)\(", f.read())}
    except OSError as e:
        die("cannot read the runtime map: %s" % e)
    if not linked:
        die("no archive entries were found in the runtime map %s" % path)
    unknown = linked.difference(*RUNTIME_LIBRARIES.values())
    if unknown:
        die("the runtime links %s, which scripts/collect-licenses.py does not list"
            % ", ".join(sorted(unknown)))
    print("collect-licenses: the runtime links " + ", ".join(sorted(linked)))


# --- texts that are put together here ---

def _first_notice(path):
    """The licence comment at the start of a file wayland-scanner made. The
    first line is the scanner's own comment."""
    text = path.read_text(encoding="utf-8")
    found = re.compile(r"^/\*.*?\*/[^\S\n]*$", re.M | re.S).search(text, text.find("\n") + 1)
    if not found or "Permission" not in found.group():
        die("%s starts with no license notice" % path)
    return found.group()


def wayland_notices(gui_build):
    """The notices of the protocol code that was generated for SDL2."""
    if not gui_build:
        die("the notices of SDL2's Wayland code need --gui-build")
    code = sorted(Path(gui_build).glob("**/wayland-generated-protocols/*.c"))
    if not code:
        die("no generated Wayland protocol code under " + str(gui_build))
    return "\n".join("%s:\n%s\n" % (path.name, _first_notice(path)) for path in code)


# --- Python in the Windows and macOS bundles ---

PYTHON_PACKAGES = {"pip", "lz4", "backports_zstd"}
PYTHON_LIBRARIES = ("bzip2", "expat", "libffi", "liblzma", "mpdecimal", "openssl-3", "sqlite", "zlib")
# system: (packages, more libraries, where Python's own licence is, remarks for the index)
PYTHONS = {
    "Windows": ("Lib/site-packages", (), "LICENSE.txt",
                ("The CPython license includes the Microsoft Distributable Code terms.",)),
    "macOS": ("lib/python3.12/site-packages", ("libedit", "ncurses"), None, ()),
}


def python_notices(system, python_dir, out):
    """Copies the texts of a bundled Python into out/python; returns its
    paragraph of the index."""
    if not python_dir:
        die("the %s-bundle part needs --python-dir" % system.lower())
    packages, more, own_licence, remarks = PYTHONS[system]
    place = out / "python"
    place.mkdir(parents=True, exist_ok=True)
    licence = "LICENSE.cpython.txt"
    shutil.copyfile(Path(python_dir, own_licence) if own_licence else TEXTS / "python" / licence,
                    place / licence)
    for library in PYTHON_LIBRARIES + more:
        text = "LICENSE.%s.txt" % library
        shutil.copyfile(TEXTS / "python" / text, place / text)

    missing = set(PYTHON_PACKAGES)
    for info in sorted(Path(python_dir, packages).glob("*.dist-info")):
        package = info.name.partition("-")[0].lower()
        if package not in missing:
            die("%s Python carries an unexpected package: %s" % (system, info.name))
        missing.remove(package)
        if not (info / "licenses").is_dir():
            die("%s Python is missing the notices for %s" % (system, info.name))
        shutil.copytree(info / "licenses", place / info.name, dirs_exist_ok=True)
    if missing:
        die("%s Python is missing packages: %s" % (system, ", ".join(sorted(missing))))
    return "\n  ".join([
        system + " Python and its packages",
        "python-build-standalone 20261026, CPython 3.12.16, PSF-2.0",
        *remarks,
        "See python/ for the library and pip, LZ4 and Zstandard notices."])


# --- collecting ---

def chosen_parts(builds):
    # Windows and macOS build switch-tools themselves, and list that one.
    own_switch_tools = any(build.endswith("-switch-tools") for build in builds)
    return [part for part in read_parts() if not set(builds).isdisjoint(part.builds)
            and not (own_switch_tools and part.version == "pacman:switch-tools")]


def index_entry(part):
    facts = [", ".join(filter(None, (look_up(part.version), part.licence))),
             part.source, ", ".join(part.texts), part.note]
    return "\n  ".join([part.name, *filter(None, facts)])


def collect(builds, out, gui_build, python_dir):
    check_cut_out()
    if "tools" in builds:
        check_translator()
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    # Paragraphs, with an empty line between them.
    index = ["The licenses of what this build of PKP2NX / Ounce2NX contains (%s).\n"
             "Each text named here is in this folder." % ", ".join(builds)]
    for part in chosen_parts(builds):
        for name, file in part.texts.items():
            (out / name).parent.mkdir(parents=True, exist_ok=True)
            if file == WAYLAND:
                (out / name).write_text(wayland_notices(gui_build), encoding="utf-8")
            elif (ROOT / file).is_file():
                shutil.copyfile(ROOT / file, out / name)
            else:
                die("%s: %s is missing" % (part.name, file))
        index.append(index_entry(part))
    for system in PYTHONS:
        if system.lower() + "-bundle" in builds:
            index.append(python_notices(system, python_dir, out))
    with open(out / "README.txt", "w", encoding="utf-8", newline="\n") as f:
        f.write("\n\n".join(index) + "\n")


def job_of(words):
    """What a command line asks for, as a function to call; None if it is not
    understood."""
    if len(words) == 2 and words[0] == "--check-runtime-map":
        return functools.partial(check_runtime_map, words[1])
    folders, builds = dict.fromkeys(("--out", "--gui-build", "--python-dir")), []
    rest = iter(words)
    for word in rest:
        if word in BUILDS:
            builds.append(word)
            continue
        value = next(rest, None) if word in folders else None
        if value is None:
            return None
        folders[word] = value
    return functools.partial(collect, builds, *folders.values()) if builds and folders["--out"] else None


def main(words):
    job = job_of(words)
    if job is None:
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        sys.exit(2)
    job()


if __name__ == "__main__":
    main(sys.argv[1:])
