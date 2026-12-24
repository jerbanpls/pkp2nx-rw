# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Will our programs start on a computer that has nothing installed?

A program built on one computer may ask for a library, or a version of one,
that others lack. These checks read that from the finished files, for
build-toolkit.py. (Windows: o2n_pe.py.) Files are given as [(name to show,
path)]; all that is wrong comes in one ValueError.
"""
import os
import re
import shutil
import subprocess

# On every Linux: the kernel's page, the loader, glibc, GCC's C and C++ runtimes.
EVERYWHERE = re.compile(
    r"(linux-(vdso|gate)\.so\.1|ld-linux[-\w.]*\.so\.\d"
    r"|(libc|libm|libstdc\+\+)\.so\.6|(libgcc_s|librt)\.so\.1|libpthread\.so\.0|libdl\.so\.2)")
# Of glibc and libstdc++, what the oldest Linux we build for has: Ubuntu 22.04.
UBUNTU_22_04 = {"GLIBC": (2, 35), "GLIBCXX": (3, 4, 30)}
SYMBOL_VERSION = re.compile(r"\b(GLIBC|GLIBCXX)_(\d+(?:\.\d+)+)\b")

MACH_O = {bytes.fromhex(m) for m in ("feedfacf", "cffaedfe", "cafebabe", "bebafeca")}
HOMEBREW = ("/opt/homebrew/", "/usr/local/")


def _starts_with(path, size):
    with open(path, "rb") as f:
        return f.read(size)


def _output(*command):
    """What a tool prints. Its failure is a ValueError with its own words."""
    done = subprocess.run(command, capture_output=True, text=True)
    if done.returncode:
        raise ValueError("%s failed: %s" % (" ".join(map(str, command)), done.stderr.strip()))
    return done.stdout


def _dotted(version):
    return ".".join(map(str, version))


# --- Linux ---

def newest_versions(path):
    """{"GLIBC": (2, 34), ...}: the highest version of each that this file
    asks for."""
    newest = {}
    for library, digits in SYMBOL_VERSION.findall(_output("objdump", "-T", path)):
        version = tuple(map(int, digits.split(".")))
        newest[library] = max(version, newest.get(library, version))
    return newest


def _foreign_libraries(path):
    """The libraries a file needs that neither every Linux has nor lies in
    its own folder (.NET's do, and are packed with it)."""
    here = os.path.dirname(os.path.abspath(path))
    # ldd says "statically linked" with a failure: not one of ours.
    listed = subprocess.run(["ldd", path], capture_output=True, text=True).stdout
    for line in listed.splitlines():
        name, _, where = line.strip().partition(" ")
        if not name or "statically" in line or EVERYWHERE.fullmatch(os.path.basename(name)):
            continue
        found = re.match(r"=> (\S+)", where)
        if not found or os.path.dirname(os.path.abspath(found.group(1))) != here:
            yield name


def check_linux(files):
    if not shutil.which("objdump"):
        raise ValueError("objdump (binutils) is needed to check the binaries' glibc versions")
    problems = []
    for name, path in files:
        if _starts_with(path, 4) != b"\x7fELF":
            continue
        problems += ["%s links %s" % (name, library) for library in _foreign_libraries(path)]
        for library, version in sorted(newest_versions(path).items()):
            oldest = UBUNTU_22_04[library]
            if version > oldest:
                problems.append("%s needs %s_%s (Ubuntu 22.04 has %s_%s)" % (
                    name, library, _dotted(version), library, _dotted(oldest)))
    if problems:
        raise ValueError("\n  ".join(["not every Linux system has these:", *problems]) +
                         "\n(build on an older system without them, or --allow-libs for a local test)")


# --- macOS ---

def homebrew_libraries(path):
    """The libraries of a Mach-O file that only a Mac with Homebrew has."""
    for line in _output("otool", "-L", path).splitlines()[1:]:
        library = line.strip().split(" (", 1)[0]
        if library.startswith(HOMEBREW):
            yield library


def macos_programs(folder):
    """The programs and libraries of a folder, for check_macos. Links are left
    out: what they lead to is there itself."""
    return [(path.relative_to(folder).as_posix(), path) for path in sorted(folder.rglob("*"))
            if path.is_file() and not path.is_symlink() and _starts_with(path, 4) in MACH_O]


def check_macos(files):
    if not shutil.which("otool"):
        raise ValueError("otool is needed to check Mach-O library dependencies on macOS")
    problems = ["%s links %s" % (name, library) for name, path in files
                if _starts_with(path, 4) in MACH_O for library in homebrew_libraries(path)]
    if problems:
        raise ValueError("\n  ".join(
            ["macOS binaries depend on Homebrew or /usr/local libraries:", *problems]))
