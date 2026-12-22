#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Unpacks a NUP container (.nup, format version 1 of
https://github.com/a55uka/nup, its SPEC.md) into the dump folder that the rest
of Ounce2NX reads:

  OUT/updates/<version>/exefs/  romfs/   an update
  OUT/base/exefs/  romfs/                the base game
  OUT/aoc/<title_id>/romfs/              its add-on content (DLC)

It writes one package, the newest update or else the base game (or the one
--version names), and the add-on content that belongs to that title. An update
that has no RomFS runs with the base game's and gets a copy of it.

A file takes its name only after its size and SHA-256 matched what the
container records; until then it is NAME.o2n-part. OUT/.o2n-nup.json, outside
exefs and romfs so it never reaches the console, notes what was begun: the
same container and folder continue a run that stopped. A package folder that
exists and did not come from this container is left alone and refused.

o2n_nupfile.py reads and checks the container.

Compressed files need zstd for Python: compression.zstd (3.14 and later) or
the backports.zstd package. "info" only needs it when the metadata does not
name the program ID.

  o2n_nup.py info FILE [--json]
  o2n_nup.py extract FILE OUT [--version N] [--title-id HEX]
                     [--only exefs|romfs|aoc] [--json]
  o2n_nup.py control FILE OUT [--version N] [--title-id HEX]

Exit status 0 when done, 1 on an error (the last line is
"o2n_nup: error: CODE: TEXT"), 2 on wrong usage. Extraction prints
"o2n_nup: progress DONE TOTAL" (bytes); with --json the last line is the
result."""

import argparse
import contextlib
import errno
import json
import os
import shutil
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from o2n_nupfile import (ADDON, BASE, KINDS, NACP_SIZE, NO_DIR, STANDALONE, T_ICON, T_NACP,  # noqa: E402
                         UPDATE, Error, Nup, damaged, is_image, zstd)

GAME_KINDS = (BASE, UPDATE)
PART = ".o2n-part"
MARKER = ".o2n-nup.json"
ROOM_MARGIN = 64 * 2 ** 20  # free space to leave
PROGRESS_EVERY = 0.25  # seconds


def say(text):
    print("o2n_nup: " + text, flush=True)


def gib(count):
    return "%.2f GiB" % (count / 2 ** 30)


def host_path(folder, parts):
    """folder plus the container's (bytes) names."""
    return os.path.join(folder, *(p.decode("utf-8", "surrogateescape") for p in parts))


# --- Choosing what to write -------------------------------------------------------

def of_program(nup, packages, title_id):
    """The packages of one program. title_id None picks it: a Switch 2 Edition
    also holds the Switch 1 program, so of several the one Switch 2 ID (04...)
    wins."""
    if title_id is None:
        programs = {p.program_id() for p in packages} - {None}
        if len(programs) <= 1:
            return packages
        switch2 = [p for p in programs if p >> 56 == 0x04]
        if len(switch2) != 1:
            raise Error("several_programs", "this NUP holds several programs: name one with "
                        "--title-id (%s)" % ", ".join("%016x" % p for p in sorted(programs)))
        title_id = switch2[0]
    mine = [p for p in packages if p.program_id() == title_id]
    nameless_bases = [p for p in packages if p.kind == BASE and p.program_id() is None]
    if mine:
        return mine + nameless_bases if len(nameless_bases) == 1 else mine
    name = nup.label()[0]
    suffix = " (%s)" % name if name else ""
    raise Error("other_game", "this NUP holds another game" + suffix)


def held(updates, base=None):
    """What there is, for a "no such package" message."""
    parts = ["the base game"] if base else []
    parts += ["update %d" % p.version for p in updates]
    return ", ".join(parts) or "nothing else"


def pick(nup, version=None, title_id=None):
    """(package to write, base game package or None). version names an update,
    0 the base game; without it the newest update wins over the base game."""
    packages = of_program(nup, nup.real(), title_id)
    bases = [p for p in packages if p.kind == BASE]
    updates = sorted((p for p in packages if p.kind == UPDATE), key=lambda p: p.version)
    if len(bases) > 1:
        raise damaged("this NUP holds %d base games" % len(bases))
    if len({p.version for p in updates}) != len(updates):
        raise damaged("this NUP holds two updates of one version")
    base = next(iter(bases), None)
    name = nup.label()[0]
    this = "this NUP" + (" (%s)" % name if name else "")
    if version == 0:
        if base:
            return base, None
        raise Error("no_package", "%s holds no base game, only %s" % (this, held(updates)))
    if version is not None:
        for package in updates:
            if package.version == version:
                return package, base
        raise Error("no_package", "%s holds no update %d, only %s"
                    % (this, version, held(updates, base)))
    newest = updates[-1] if updates else base
    if newest is None:
        raise Error("no_package", "%s holds no game, only DLC" % this)
    return newest, base if updates else None


def addons_for(nup, pid):
    """The add-on content with files for application pid, by title ID: their
    IDs are pid + 0x1000 + n with n below 0x1000."""
    if pid is None:
        return []
    found = [p for p in nup.packages
             if p.kind == ADDON and not p.empty() and p.romfs != NO_DIR
             and p.title_id & ~0xFFF == pid + 0x1000]
    return sorted(found, key=lambda p: p.title_id)


class Target:
    """One package folder to write: its files and its folders (empty ones
    too, a game may list them)."""

    def __init__(self, nup, package):
        self.nup = nup
        self.package = package
        self.rel = package.rel()
        self.files = []  # (path parts, file index)
        self.dirs = []   # path parts

    def add(self, top, folder):
        self.files.extend(self.nup.walk(folder, (top,)))
        self.dirs.append((top,))
        self.dirs.extend(self.nup.walk_dirs(folder, (top,)))

    def size(self):
        return sum(self.nup.files[i][1] for _, i in self.files)


def game_target(nup, package, base, only):
    target = Target(nup, package)
    if only in (None, "exefs"):
        if package.exefs == NO_DIR or nup.child(package.exefs, b"main.npdm") is None:
            raise Error("no_code", "the %s has no exefs/main.npdm" % package.what())
        target.add(b"exefs", package.exefs)
    if only in (None, "romfs"):
        romfs = package.romfs
        if romfs == NO_DIR and base:
            romfs = base.romfs
        if romfs == NO_DIR:
            raise Error("no_romfs", "the %s has no romfs, and no base game here has one"
                        % package.what())
        target.add(b"romfs", romfs)
    return target


def addon_target(nup, package):
    target = Target(nup, package)
    target.add(b"romfs", package.romfs)
    return target


def choose_targets(nup, version, title_id, only):
    """(the package the result describes, the folders to write)"""
    if only == "aoc":
        if title_id is None:
            title_id = pick(nup, version)[0].program_id()
        addons = addons_for(nup, title_id)
        if not addons:
            raise Error("no_package", "this NUP holds no add-on content for that title")
        return addons[0], [addon_target(nup, a) for a in addons]
    package, base = pick(nup, version, title_id)
    targets = [game_target(nup, package, base, only)]
    if only != "exefs":
        targets += [addon_target(nup, a) for a in addons_for(nup, package.program_id())]
    return package, targets


# --- The marker and the files beside the dump -----------------------------------

def load_marker(out):
    try:
        with open(os.path.join(out, MARKER), encoding="utf-8") as f:
            marker = json.load(f)
    except (OSError, ValueError):
        return {}
    return marker if isinstance(marker, dict) else {}


def save_marker(out, marker):
    path = os.path.join(out, MARKER)
    with open(path + ".tmp", "w", encoding="utf-8") as f:
        json.dump(marker, f, indent=1, sort_keys=True)
    os.replace(path + ".tmp", path)


def drop_parts(folder):
    """Removes the unfinished files a stopped run left."""
    for top, _subfolders, names in os.walk(folder):
        for name in names:
            if name.endswith(PART):
                os.remove(os.path.join(top, name))


def free_room(path):
    """Free bytes where `path` is, or will be made."""
    path = os.path.abspath(path)
    while not os.path.isdir(path) and os.path.dirname(path) != path:
        path = os.path.dirname(path)
    return shutil.disk_usage(path).free


def write_via_part(path, data):
    with open(path + PART, "wb") as f:
        f.write(data)
    os.replace(path + PART, path)


def game_record(package, kind):
    """A metadata record of a base game or update package, else None."""
    if package is None or package.kind not in GAME_KINDS:
        return None
    return package.meta().get(kind)


def save_icon(out, k):
    """Puts the game's icon next to the dump as icon.jpg or icon.png, where the
    desktop app looks when no icon was chosen; one that is there stays.
    Returns the icon's path, or None."""
    data = game_record(k, T_ICON)
    if not is_image(data):
        return None
    for name in ("icon.jpg", "icon.png"):
        there = os.path.join(out, name)
        if os.path.isfile(there):
            return there
    path = os.path.join(out, "icon.png" if data.startswith(b"\x89PNG") else "icon.jpg")
    write_via_part(path, data)
    return path


def save_control(out, k):
    """Puts the game's control data next to the dump as control.nacp
    (pack-game.py reads the save sizes there), rewriting it when it differs, as
    after an update. Returns its path, or None when the package has none."""
    data = game_record(k, T_NACP)
    if data is None or len(data) != NACP_SIZE:
        return None
    path = os.path.join(out, "control.nacp")
    try:
        with open(path, "rb") as f:
            current = f.read()
    except OSError:
        current = None
    if current != data:
        write_via_part(path, data)
    return path


# --- Extraction ------------------------------------------------------------------

def is_written(path, size):
    """Whether an earlier run finished this file (it only gets its name then)."""
    try:
        return os.path.getsize(path) == size and not os.path.islink(path)
    except OSError:
        return False


class Progress:
    def __init__(self, total):
        self.total = total
        self.done = 0  # bytes of the finished files
        self.last = 0.0

    def tick(self, more=0):
        now = time.monotonic()
        if now - self.last >= PROGRESS_EVERY:
            say("progress %d %d" % (self.done + more, self.total))
            self.last = now


def write_file(nup, index, path, when, progress):
    """One file of the container to `path`, dated `when`."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if not os.path.islink(path) and os.path.isdir(path):
        raise Error("exists", "%s is a folder" % path)
    unfinished = path + PART
    complete = False
    try:
        with open(unfinished, "wb") as out:
            nup.copy(index, out, progress.tick)
        complete = True
    finally:
        if not complete:
            with contextlib.suppress(OSError):
                os.remove(unfinished)
    os.replace(unfinished, path)
    os.utime(path, ns=(when, when))


def write_target(nup, target, folder, resume, when, progress):
    """Writes one package folder; returns how many files it wrote. With resume,
    files an earlier run finished are kept."""
    say("%s, %s: %d files, %s -> %s"
        % (os.path.basename(nup.path), target.package.what(), len(target.files),
           gib(target.size()), folder))
    for parts in target.dirs:
        path = host_path(folder, parts)
        if os.path.lexists(path) and not os.path.isdir(path):
            raise Error("exists", "%s is there and is no folder" % path)
        os.makedirs(path, exist_ok=True)
    written = 0
    for parts, index in target.files:
        size = nup.files[index][1]
        path = host_path(folder, parts)
        if not (resume and is_written(path, size)):
            write_file(nup, index, path, when, progress)
            written += 1
        progress.done += size
        progress.tick()
    return written


def extract(nup, out, version=None, title_id=None, only=None):
    identity = {"size": len(nup.mm), "toc_sha256": nup.toc_sha}
    marker = load_marker(out)
    when = os.stat(nup.path).st_mtime_ns  # the files get the container's date
    package, targets = choose_targets(nup, version, title_id, only)

    # What this same container began here before may be continued.
    same = marker.get("nup") == identity
    begun = marker.get("started", []) if same else []
    finished = marker.get("done", []) if same else []
    for target in targets:
        folder = os.path.join(out, target.rel)
        if os.path.lexists(folder) and target.rel not in begun:
            raise Error("exists", "%s is there already and was not written from this NUP"
                        % folder)

    total = sum(t.size() for t in targets)
    left = 0
    for target in targets:
        folder = os.path.join(out, target.rel)
        resume = target.rel in begun
        if resume:
            drop_parts(folder)
        for parts, index in target.files:
            size = nup.files[index][1]
            if not (resume and is_written(host_path(folder, parts), size)):
                left += size
    room = free_room(out)
    if left + ROOM_MARGIN > room:
        raise Error("no_room", "it needs %s in %s, %s is free" % (gib(left), out, gib(room)))
    os.makedirs(out, exist_ok=True)
    marker = {"nup": identity, "started": sorted(set(begun) | {t.rel for t in targets}),
              "done": finished}
    save_marker(out, marker)

    progress = Progress(total)
    written = 0
    addons = []
    for target in targets:
        written += write_target(nup, target, os.path.join(out, target.rel), target.rel in begun,
                                when, progress)
        for top in {parts[0].decode() for parts, _ in target.files}:
            entry = target.rel + "/" + top
            if entry not in marker["done"]:
                marker["done"].append(entry)
        if target.package.kind == ADDON:
            addons.append("%016x" % target.package.title_id)
    marker["done"].sort()
    save_marker(out, marker)

    main_package = None if only == "aoc" else package
    icon = save_icon(out, main_package)
    control = save_control(out, main_package)
    count = sum(len(t.files) for t in targets)
    say("progress %d %d" % (total, total))
    say("wrote %d of %d files, %s in all" % (written, count, gib(total)))
    folder = os.path.join(out, package.rel())
    return {"folder": folder, "exefs": os.path.join(folder, "exefs"), "kind": KINDS[package.kind],
            "version": package.version, "files": count, "written": written, "bytes": total,
            "addons": addons, "icon": icon, "control": control}


# --- info ------------------------------------------------------------------------

def package_info(package):
    pid = package.program_id() if package.kind in GAME_KINDS else None
    return {"index": package.index, "kind": KINDS[package.kind],
            "title_id": "%016x" % package.title_id,
            "program_id": "" if pid is None else "%016x" % pid,
            "version": package.version, "standalone": bool(package.flags & STANDALONE),
            "exefs": package.exefs != NO_DIR, "romfs": package.romfs != NO_DIR,
            "bytes": package.bytes(), "empty": package.empty()}


def info(nup):
    name, display = nup.label()
    return {"name": name, "display_version": display, "size": len(nup.mm),
            "packages": [package_info(p) for p in nup.packages], "zstd": zstd is not None}


def info_line(p):
    kind = p["kind"]
    if kind == "update":
        kind += " %d" % p["version"]
    words = [p["program_id"] or p["title_id"]]
    if p["exefs"]:
        words.append("exefs")
    if p["romfs"]:
        words.append("romfs")
    words.append("(no files)" if p["empty"] else gib(p["bytes"]))
    if p["standalone"]:
        words.append("standalone")
    return "  %d %-12s %s" % (p["index"], kind, " ".join(words))


# --- Command line ------------------------------------------------------------------

def parser():
    ap = argparse.ArgumentParser(prog="o2n_nup.py", description=__doc__.split("\n\n")[0])
    commands = ap.add_subparsers(dest="cmd", required=True)

    def command(name, text):
        sub = commands.add_parser(name, help=text)
        sub.add_argument("file")
        return sub

    def selection(sub):
        sub.add_argument("--version", type=int,
                         help="the update's version number; 0: the base game")
        sub.add_argument("--title-id", help="the program's ID (16 hex digits)")

    command("info", "what the NUP holds").add_argument("--json", action="store_true")
    sub = command("extract", "write one package out as a dump folder")
    sub.add_argument("out")
    selection(sub)
    sub.add_argument("--only", choices=("exefs", "romfs", "aoc"))
    sub.add_argument("--json", action="store_true")
    sub = command("control", "write only the game's control data (control.nacp) beside a dump "
                  "unpacked before it was kept")
    sub.add_argument("out")
    selection(sub)
    return ap


def cmd_info(nup, args, title_id):
    found = info(nup)
    if args.json:
        print(json.dumps(found), flush=True)
        return
    display = found["display_version"]
    print("%s%s, %s" % (found["name"] or os.path.basename(args.file),
                        " " + display if display else "", gib(found["size"])))
    for package in found["packages"]:
        print(info_line(package))


def cmd_control(nup, args, title_id):
    path = save_control(args.out, pick(nup, args.version, title_id)[0])
    if path is None:
        raise Error("no_control", "that package carries no control data")
    say("wrote %s" % path)


def cmd_extract(nup, args, title_id):
    result = extract(nup, args.out, args.version, title_id, args.only)
    if args.json:
        print(json.dumps(result), flush=True)


COMMANDS = {"info": cmd_info, "control": cmd_control, "extract": cmd_extract}


def os_error_line(e):
    """A folder that cannot be written and a full drive have codes of their
    own: choosing another folder helps with those."""
    if e.errno in (errno.EACCES, errno.EPERM, errno.EROFS):
        code = "no_write"
    elif e.errno in (errno.ENOSPC, getattr(errno, "EDQUOT", errno.ENOSPC)):
        code = "no_room"
    else:
        code = "io"
    if code == "no_write" and e.filename:
        return "error: no_write: cannot write to %s" % e.filename
    where = ": " + e.filename if e.filename else ""
    return "error: %s: %s%s" % (code, e.strerror or e, where)


def chosen_title(args):
    """The title ID of --title-id; None without one. Not each command has it."""
    digits = getattr(args, "title_id", None)
    try:
        return int(digits, 16) if digits else None
    except ValueError:
        raise Error("usage", "--title-id takes 16 hex digits") from None


def main(argv=None):
    args = parser().parse_args(argv)
    try:
        title = chosen_title(args)
        with Nup(args.file) as nup:
            COMMANDS[args.cmd](nup, args, title)
    except Error as e:
        say("error: %s: %s" % (e.code, e.text))
        return 1
    except OSError as e:
        say(os_error_line(e))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
