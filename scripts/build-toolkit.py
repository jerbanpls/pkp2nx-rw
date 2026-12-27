#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Packs everything built from this commit that a PC needs, for a release.

usage: scripts/build-toolkit.py [--commit SHA] [--out DIR] [--switch-build DIR] [--allow-libs]
       scripts/build-toolkit.py --check FILE...    (only look at other programs' libraries)

The result is dist/pkp2nx-toolkit-<os>-<arch>.zip, made on each system for
itself. With it nobody has to install devkitPro, meson or the .NET SDK: the
desktop app gets the source of a commit and puts the toolkit of the same
commit into it (tools/engine/o2n_fetch.py). In it:

  build/                the Switch files, the same for every system: the
                        runtime, the settings app, the Rescue app and
                        switch-files.json, which tells that they belong
                        together
  build/licenses/       the licence of all that is in the toolkit
  external/bin/         hacbrewpack, npdmtool and nacptool, which make a
                        title; o2n-uam, the shader compiler; o2n-lsfg-prep and
                        o2n-lsfg-verify, for frame generation; on Windows also o2n-mtp.exe for USB, and ffmpeg/ for
                        the movies (scripts/o2n_ffmpeg_win.py)
  external/xlate/       the shader translator with its own .NET runtime
  manifest.json         commit, system, the SHA-256 of each file, and where
                        the programs of others come from

Beside it go hacbrewpack-source-<commit>.zip, which the GPL-2.0 asks for
(scripts/toolkit_hacbrewpack.py), and the line of each in SHA256SUMS. The
Python scripts are not in the toolkit, they are in the source. Nor is the
extractor's Python: the app sets that up from tools/shaders/requirements.txt
or brings it along.

The programs must start on other computers too, so their libraries are looked
at (scripts/toolkit_libs.py). For Linux that means: build on Ubuntu 22.04, and
without jemalloc, which uam would link if it is there. --allow-libs leaves
the check out, for tests on this computer.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "scripts"), str(ROOT / "tools" / "engine")]
import o2n_fetch  # noqa: E402
import o2n_ffmpeg_win  # noqa: E402
import o2n_nso  # noqa: E402
import o2n_payload  # noqa: E402
import o2n_pe  # noqa: E402
import toolkit_hacbrewpack  # noqa: E402
import toolkit_libs  # noqa: E402
from o2n_ffmpeg_win import sha256  # noqa: E402

BIN, XLATE = "external/bin/", "external/xlate/"
USB_HELPER = BIN + "o2n-mtp.exe"


def die(msg):
    sys.exit("build-toolkit: " + str(msg))


def files_below(folder):
    """The files of a folder, folder by folder, in name order."""
    for place, folders, names in os.walk(folder):
        folders.sort()
        yield from (Path(place, name) for name in sorted(names))


def head_of(checkout):
    """The commit a checkout is at; "" without one."""
    done = subprocess.run(["git", "-C", str(checkout), "rev-parse", "HEAD"], capture_output=True, text=True)
    return "" if done.returncode else done.stdout.strip()


# --- what goes into the zip ---

class Contents:
    """The files of the toolkit: (name in the zip, path here)."""

    def __init__(self, system):
        self.files = []
        self.exe = ".exe" if system == "windows" else ""  # how programs end there

    def add(self, name, path, how):
        """One file that has to be there; `how` says how to get it."""
        if not path or not os.path.isfile(path):
            die("%s is missing (%s)" % (name, how))
        self.files.append((name, str(path)))

    def program(self, name, how):
        """One of external/bin."""
        name = BIN + name + self.exe
        self.add(name, ROOT / name, how)

    def tree(self, name, folder, skip=lambda file: False):
        self.files += [(name + file.relative_to(folder).as_posix(), str(file))
                       for file in files_below(folder) if not skip(file)]


def add_switch_files(contents, folder):
    runtime = folder / "pkp2nx-game.nso"
    contents.add("build/pkp2nx-game.nso", runtime, "make")
    try:
        lacking = o2n_nso.built_with_stock_uam(runtime)
    except (OSError, ValueError) as e:
        die("build/pkp2nx-game.nso cannot be read (%s)" % e)
    if lacking:
        die("this build/pkp2nx-game.nso has no upscalers, because our uam was not there when it was "
            "made. Run scripts/build-shader-tools.sh --uam-only, make clean, make")
    for name in ("PKP2NX.nro", "PKP2NX-Rescue.nro", o2n_payload.INDEX):
        contents.add("build/" + name, folder / name, "make app")
    o2n_payload.verify(folder)


def devkitpro_tool(name):
    """Linux: a program of devkitPro's switch-tools, wherever it is installed."""
    home = os.environ.get("DEVKITPRO") or "/opt/devkitpro"
    ours, theirs = ROOT / BIN / name, Path(home, "tools", "bin", name)
    return ours if ours.is_file() else shutil.which(name) or theirs


def add_title_tools(contents, system):
    contents.program("hacbrewpack", "scripts/build-hacbrewpack.sh")
    for name in ("npdmtool", "nacptool"):
        if system == "linux":
            contents.add(BIN + name, devkitpro_tool(name), "devkitPro's switch-tools")
        else:
            contents.program(name, "scripts/build-switch-tools.sh")


def add_windows_programs(contents):
    contents.add(USB_HELPER, ROOT / USB_HELPER, "scripts/build-mtp.sh")
    try:
        archive = o2n_ffmpeg_win.fetch(str(ROOT / "external"))
        contents.files += o2n_ffmpeg_win.extract(archive, str(ROOT / "build" / "toolkit-ffmpeg"))
    except (OSError, ValueError) as e:
        die("the Windows ffmpeg is missing (%s)" % e)


def add_translator(contents):
    """external/xlate, which must have been built with its own .NET."""
    folder = ROOT / "external" / "xlate"
    contents_of = {file.name for file in folder.glob("*") if file.is_file()}
    for name in ("o2n_xlate.dll",) + (("o2n_xlate.exe",) if contents.exe else ()):
        if name not in contents_of:
            die("%s%s is missing (make shader-tools)" % (XLATE, name))
    if contents_of.isdisjoint(["coreclr.dll"] if contents.exe else ["libcoreclr.so", "libcoreclr.dylib"]):
        die("the translator in external/xlate would need an installed .NET; build it once more with "
            "O2N_XLATE_SELF_CONTAINED=1 make shader-tools")
    contents.tree(XLATE, folder, skip=lambda file: file.suffix == ".pdb" or file.name == ".o2n-stamp")


def add_licences(contents, system):
    builds = ["settings", "runtime", "tools"]
    builds += {"macos": ["macos-switch-tools"],
               "windows": ["windows-mingw", "bundled-sdl2", "windows-switch-tools", "windows-mtp",
                           "windows-ffmpeg"]}.get(system, [])
    folder = ROOT / "build" / "toolkit-licenses"
    shutil.rmtree(folder, ignore_errors=True)
    done = subprocess.run([sys.executable, "-I", str(ROOT / "scripts" / "collect-licenses.py"),
                           *builds, "--out", str(folder)])
    if done.returncode:
        die("the license texts are incomplete (scripts/collect-licenses.py)")
    contents.tree("build/licenses/", folder)


def collect(system, switch_build):
    contents = Contents(system)
    add_switch_files(contents, switch_build)
    contents.program("o2n-lsfg-verify", "scripts/build-lsfg-verify.sh")
    contents.program("o2n-lsfg-prep", "scripts/build-lsfg-prep.sh")
    add_title_tools(contents, system)
    if system == "windows":
        add_windows_programs(contents)
    contents.program("o2n-uam", "make shader-tools")
    add_translator(contents)
    return contents


# --- where the programs of others come from ---

def switch_tools_source(exe):
    """Windows and macOS build switch-tools with scripts/build-switch-tools.sh.
    What is packed must be of the commit named there."""
    script = (ROOT / "scripts" / "build-switch-tools.sh").read_text(encoding="utf-8")
    url = re.search(r"^URL=(\S+)$", script, re.M)
    commit = re.search(r"^COMMIT=([a-f0-9]{40})$", script, re.M)
    if not (url and commit):
        die("scripts/build-switch-tools.sh does not name a URL and commit")
    url, commit = url.group(1), commit.group(1)
    for name in ("npdmtool", "nacptool"):
        program = BIN + name + exe
        note = ROOT / (program + ".commit")
        if not note.is_file() or note.read_text(encoding="utf-8").strip() != commit:
            die("%s was not built from commit %s (run scripts/build-switch-tools.sh)"
                % (program, commit[:12]))
    if head_of(ROOT / "external" / "switch-tools-src") != commit:
        die("external/switch-tools-src is not at commit %s" % commit[:12])
    return {"url": url, "commit": commit, "license": "ISC"}


# --- libraries ---

def check_pe(files):
    """o2n_pe.validate with a heading for its complaints; the number of files."""
    try:
        return o2n_pe.validate(files)
    except ValueError as e:
        raise ValueError("Windows PE imports:\n  %s" % e) from None


def check_libraries(system, files):
    if system == "linux":
        toolkit_libs.check_linux(files)
    elif system == "macos":
        toolkit_libs.check_macos(files)
    elif system == "windows":
        check_pe(files)
        # Once more alone: not even a DLL of the toolkit may be missing beside it.
        check_pe([file for file in files if file[0] == USB_HELPER])


def check_only(system, given):
    """--check: the same for files (on Windows also folders) built elsewhere."""
    if system == "macos":
        toolkit_libs.check_macos([(file, file) for file in given])
        return "%d Mach-O file(s) link system libraries only" % len(given)
    if system != "windows":
        toolkit_libs.check_linux([(file, file) for file in given])
        return "%d file(s) run on Ubuntu 22.04 and newer" % len(given)
    files = {}
    for path in (Path(file).resolve() for file in given):
        found = [p for _name, p in o2n_pe.tree_files(path)] if path.is_dir() else \
            [path, *path.parent.glob("*.dll")]
        files.update((p.as_posix(), p) for p in found)
    count = check_pe(files.items())
    if not count:
        raise ValueError("no PE files to check")
    return "Windows PE imports verified for %d files" % count


# --- writing ---

def is_program(name):
    return name.startswith(BIN) or name in (XLATE + "o2n_xlate", XLATE + "o2n_xlate.exe")


def write_zip(path, files, manifest):
    part = path.with_name(path.name + ".tmp")
    with zipfile.ZipFile(part, "w", zipfile.ZIP_DEFLATED) as packed:
        packed.writestr("manifest.json", json.dumps(manifest, indent=1))
        for name, file in files:
            entry = zipfile.ZipInfo.from_file(file, name)
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.external_attr = (0o100755 if is_program(name) else 0o100644) << 16
            packed.writestr(entry, Path(file).read_bytes())
    part.replace(path)


def note_sums(folder, names):
    """Puts the checksums of these files into SHA256SUMS. Lines of other
    files stay: each system adds its own."""
    path = folder / "SHA256SUMS"
    known = path.read_text(encoding="utf-8").splitlines() if path.is_file() else []
    sums = {row[1]: row[0] for row in map(str.split, known) if len(row) == 2}
    sums.update((name, sha256(folder / name)) for name in names)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.writelines("%s  %s\n" % (sums[name], name) for name in sorted(sums))


def build(args, system, machine):
    if (system, machine != "x86_64") == ("windows", True):
        die("the Windows toolkit targets x86_64")
    commit = args.commit or head_of(ROOT)
    if not re.fullmatch("[0-9a-f]{40}", commit):
        die("--commit takes the whole ID of a commit, 40 digits in lower case (got %r)" % commit)
    out = Path(args.out).absolute()

    contents = collect(system, Path(args.switch_build))
    sources = {}
    if system in ("windows", "macos"):
        sources["switch_tools"] = switch_tools_source(contents.exe)
    if system == "windows":
        sources["ffmpeg"] = o2n_ffmpeg_win.SOURCE
    if not args.allow_libs:
        check_libraries(system, contents.files)
    add_licences(contents, system)
    out.mkdir(parents=True, exist_ok=True)
    source_zip, sources["hacbrewpack"] = toolkit_hacbrewpack.write_source(out)

    toolkit = out / ("pkp2nx-toolkit-%s-%s.zip" % (system, machine))
    write_zip(toolkit, contents.files, {
        "commit": commit, "os": system, "arch": machine,
        "built": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "files": {name: sha256(file) for name, file in contents.files},
        "sources": sources})
    note_sums(out, (toolkit.name, source_zip))
    return "%s (%d files, %.1f MiB) for commit %s" % (
        toolkit, len(contents.files), toolkit.stat().st_size / 2 ** 20, commit[:12])


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--commit", help="the checkout's commit (default: git rev-parse HEAD)")
    parser.add_argument("--out", default=str(ROOT / "dist"))
    parser.add_argument("--switch-build", default=str(ROOT / "build"), metavar="DIR",
                        help="directory containing pkp2nx-game.nso and PKP2NX.nro")
    parser.add_argument("--allow-libs", action="store_true", help="do not check the libraries")
    parser.add_argument("--check", nargs="+", metavar="FILE", help="only check these files' libraries")
    args = parser.parse_args()
    system, machine = o2n_fetch.system_tag()
    try:
        if not args.check:
            done = build(args, system, machine)
        elif args.allow_libs:
            done = "dependency checks skipped (--allow-libs)"
        else:
            done = check_only(system, args.check)
    except (OSError, ValueError) as e:
        die(e)
    print("build-toolkit: " + done)


if __name__ == "__main__":
    main()
