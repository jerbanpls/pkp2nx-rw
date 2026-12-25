#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Unpacks a NUP container (.nup, format version 1 of
https://github.com/a55uka/nup, its SPEC.md) into the dump folder that the rest
of Ounce2NX reads:

  OUT/updates/<version>/exefs/, romfs/   an update, with the RomFS it runs on
  OUT/base/exefs/, romfs/                the base game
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
import stat
import sys
import time
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from o2n_nupfile import (ADDON, BASE, KINDS, NACP_SIZE, NO_DIR, STANDALONE, T_ICON, T_NACP,  # noqa: E402
                         UPDATE, Error, Nup, damaged, is_image, zstd)

GAME_KINDS = (BASE, UPDATE)
PART = ".o2n-part"  # a file that is being written; dumps begun by older versions have such files too
ROOM_MARGIN = 64 * 2 ** 20  # free space to leave
PROGRESS_EVERY = 0.25  # seconds
SCANNER_DONE_IN = 10  # seconds
WINDOWS = os.name == "nt"


def say(text):
    print("o2n_nup:", text, flush=True)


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
    raise Error("other_game", "%s has nothing for %016x" % (called(nup), title_id))


def called(nup):
    """The container in a message: with the game's name, if it has one."""
    name, _version = nup.label()
    return "this NUP (%s)" % name if name else "this NUP"


def pick(nup, version=None, title_id=None):
    """(package to write, base game package or None). version names an update,
    0 the base game; without it the newest update wins over the base game."""
    base, updates = None, {}
    for package in of_program(nup, nup.real(), title_id):
        if package.kind == UPDATE:
            if updates.setdefault(package.version, package) is not package:
                raise damaged("this NUP holds update %d twice" % package.version)
        elif package.kind == BASE:
            if base is not None:
                raise damaged("this NUP holds the base game twice")
            base = package
    if version is None:
        version = max(updates, default=0)
        chosen = updates.get(version, base)
    else:
        chosen = updates.get(version) if version else base
    if chosen is None:
        there = ["the base game"] * (base is not None) + ["update %d" % n for n in sorted(updates)]
        raise Error("no_package", "%s has no %s, only %s"
                    % (called(nup), "update %d" % version if version else "base game",
                       ", ".join(there) or "add-on content"))
    return chosen, None if chosen is base else base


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
        self.begun = False  # by an earlier run, whose finished files stay

    def add(self, top, folder):
        self.files.extend(self.nup.walk(folder, (top,)))
        self.dirs.append((top,))
        self.dirs.extend(self.nup.walk_dirs(folder, (top,)))

    def size(self):
        return sum(self.nup.files[i][1] for _, i in self.files)

    def resume(self, folder):
        """Goes on with what an earlier run wrote in this target's folder,
        without the files it had only begun."""
        self.begun = True
        for top, _subfolders, names in os.walk(folder):
            for name in names:
                if name.endswith(PART):
                    os.remove(os.path.join(top, name))

    def files_in(self, folder):
        """(file index, its path in the folder, size, is it still to write) of
        each file. A container can have an add-on twice, so what is written is
        looked up only when the loop gets there."""
        for parts, index in self.files:
            path, size = host_path(folder, parts), self.nup.files[index][1]
            yield index, path, size, not (self.begun and is_written(path, size))


def code_folder(nup, package, base):
    """The container's folder with the package's own code."""
    if package.exefs == NO_DIR or nup.child(package.exefs, b"main.npdm") is None:
        raise Error("no_code", "the %s has no exefs/main.npdm" % package.what())
    return package.exefs


def data_folder(nup, package, base):
    """The container's folder with the RomFS the package runs on."""
    for source in (package, base):
        if source is not None and source.romfs != NO_DIR:
            return source.romfs
    raise Error("no_romfs", "the %s has no romfs, and no base game here has one" % package.what())


def game_target(nup, package, base, only):
    target = Target(nup, package)
    for top, find in (("exefs", code_folder), ("romfs", data_folder)):
        if only in (top, None):
            target.add(top.encode(), find(nup, package, base))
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

class Marker:
    """The note in the dump folder on the container it is written from: which
    package folders were begun, and which exefs and romfs are finished."""

    NAME = ".o2n-nup.json"  # stopped runs of older versions go on by it too

    def __init__(self, nup, out):
        self.path = os.path.join(out, self.NAME)
        self.nup = {"size": len(nup.mm), "toc_sha256": nup.toc_sha}
        noted = self.read(self.path)
        if noted.get("nup") != self.nup:  # another container's: nothing of it counts
            noted = {}
        self.started = noted.get("started", [])
        self.done = noted.get("done", [])

    @staticmethod
    def read(path):
        """What is noted there; {} if there is nothing to use."""
        with contextlib.suppress(OSError, ValueError):
            noted = json.loads(Path(path).read_text(encoding="utf-8"))
            if isinstance(noted, dict):
                return noted
        return {}

    def begin(self, targets):
        self.started = sorted({*self.started, *(target.rel for target in targets)})
        self.save()

    def finish(self, targets):
        written = {target.rel + "/" + parts[0].decode()
                   for target in targets for parts, _ in target.files}
        self.done = sorted(self.done + [entry for entry in written if entry not in self.done])
        self.save()

    def save(self):
        noted = {"nup": self.nup, "started": self.started, "done": self.done}
        write_via_part(self.path, json.dumps(noted, indent=1, sort_keys=True).encode("ascii"))


def folder_above(path):
    """The folder that `path` is, or the nearest one there is above it."""
    path = os.path.abspath(path)
    while not os.path.isdir(path) and os.path.dirname(path) != path:
        path = os.path.dirname(path)
    return path


def finish_part(path):
    """Gives a written file its name. Windows refuses that while a virus
    scanner reads the file, which is over in a moment."""
    until = None
    while True:
        try:
            return os.replace(path + PART, path)
        except PermissionError:
            if not WINDOWS:
                raise
            if until is None:
                until = time.monotonic() + SCANNER_DONE_IN
                say("another program has %s open: waiting up to %d seconds"
                    % (os.path.basename(path), SCANNER_DONE_IN))
            elif time.monotonic() > until:
                raise Error("in_use", "another program has %s open, most likely your virus scanner"
                            % path) from None
        time.sleep(0.05)


def write_via_part(path, data):
    with open(path + PART, "wb") as f:
        f.write(data)
    finish_part(path)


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
    with contextlib.suppress(OSError):
        there = os.lstat(path)
        return stat.S_ISREG(there.st_mode) and there.st_size == size
    return False


class Progress:
    def __init__(self, total):
        self.total = total
        self.done = 0  # bytes of the finished files
        self.shown = 0.0

    def show(self, more=0):
        say("progress %d %d" % (self.done + more, self.total))

    def tick(self, more=0):
        """show(), but not more often than the app can use."""
        waited = time.monotonic() - self.shown
        if waited >= PROGRESS_EVERY:
            self.show(more)
            self.shown += waited


def write_file(nup, index, path, when, progress):
    """One file of the container to `path`, dated `when`."""
    if not os.path.islink(path) and os.path.isdir(path):
        raise Error("exists", path + " is a folder")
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
    os.utime(unfinished, ns=(when, when))
    finish_part(path)


def write_target(nup, target, folder, when, progress):
    """Writes one package folder, except for the files that are there from an
    earlier run; returns how many it wrote."""
    say("%s, %s: %d files, %s -> %s"
        % (os.path.basename(nup.path), target.package.what(), len(target.files),
           gib(target.size()), folder))
    for parts in target.dirs:
        path = host_path(folder, parts)
        if os.path.lexists(path) and not os.path.isdir(path):
            raise Error("exists", "%s is there and is no folder" % path)
        os.makedirs(path, exist_ok=True)
    written = 0
    for index, path, size, missing in target.files_in(folder):
        if missing:
            write_file(nup, index, path, when, progress)
            written += 1
        progress.done += size
        progress.tick()
    return written


def extract(nup, out, version, title_id, only):
    """Writes what the options choose into the dump folder `out`; returns the
    result line for the app."""
    marker = Marker(nup, out)
    when = os.stat(nup.path).st_mtime_ns  # the files get the container's date
    package, targets = choose_targets(nup, version, title_id, only)

    # What this same container began here before may be continued.
    begun = [target for target in targets if target.rel in marker.started]
    for target in targets:
        folder = os.path.join(out, target.rel)
        if os.path.lexists(folder) and target not in begun:
            raise Error("exists", "%s is there already and was not written from this NUP"
                        % folder)
    for target in begun:
        target.resume(os.path.join(out, target.rel))

    left = sum(size for target in targets
               for _, _, size, missing in target.files_in(os.path.join(out, target.rel)) if missing)
    room = shutil.disk_usage(folder_above(out)).free
    if room < left + ROOM_MARGIN:
        raise Error("no_room", "%s more would go to %s, whose drive has %s free"
                    % (gib(left), out, gib(room)))
    os.makedirs(out, exist_ok=True)
    marker.begin(targets)

    progress = Progress(sum(target.size() for target in targets))
    written = sum(write_target(nup, target, os.path.join(out, target.rel), when, progress)
                  for target in targets)
    marker.finish(targets)
    addons = ["%016x" % target.package.title_id for target in targets
              if target.package.kind == ADDON]

    main_package = None if only == "aoc" else package
    icon = save_icon(out, main_package)
    control = save_control(out, main_package)
    count = sum(len(t.files) for t in targets)
    progress.show()
    say("wrote %d of %d files, %s in all" % (written, count, gib(progress.total)))
    folder = os.path.join(out, package.rel())
    return {"folder": folder, "exefs": os.path.join(folder, "exefs"), "kind": KINDS[package.kind],
            "version": package.version, "files": count, "written": written,
            "bytes": progress.total, "addons": addons, "icon": icon, "control": control}


# --- info ------------------------------------------------------------------------

def package_info(package):
    pid = package.program_id() if package.kind in GAME_KINDS else None
    return {"index": package.index, "kind": KINDS[package.kind],
            "title_id": "%016x" % package.title_id,
            "program_id": "" if pid is None else "%016x" % pid,
            "version": package.version, "standalone": bool(package.flags & STANDALONE),
            "exefs": package.exefs != NO_DIR, "romfs": package.romfs != NO_DIR,
            "bytes": package.bytes(), "empty": package.empty()}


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
    about, _, _ = __doc__.partition("\n\n")
    ap = argparse.ArgumentParser(prog="o2n_nup.py", description=about)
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
    """What the container holds: for people, or for the app as JSON, which
    also says whether this Python can unpack all of it."""
    name, display = nup.label()
    size, packages = len(nup.mm), [package_info(package) for package in nup.packages]
    if args.json:
        print(json.dumps({"name": name, "display_version": display, "size": size,
                          "packages": packages, "zstd": zstd is not None}), flush=True)
        return
    print("%s%s, %s" % (name or os.path.basename(args.file), " " + display if display else "",
                        gib(size)))
    for package in packages:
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


def os_error(e):
    """"code: text" for a file that could not be read or written. A folder that
    cannot be written and a full drive have codes of their own: choosing
    another folder helps with those."""
    if e.errno in (errno.EACCES, errno.EPERM, errno.EROFS):
        code = "no_write"
    elif e.errno in (errno.ENOSPC, getattr(errno, "EDQUOT", errno.ENOSPC)):
        code = "no_room"
    else:
        code = "io"
    if code == "no_write" and e.filename:
        return "no_write: cannot write to %s" % e.filename
    where = ": " + e.filename if e.filename else ""
    return "%s: %s%s" % (code, e.strerror or e, where)


def chosen_title(args):
    """The title ID of --title-id; None without one. Not each command has it."""
    digits = getattr(args, "title_id", None)
    try:
        return int(digits, 16) if digits else None
    except ValueError:
        raise Error("usage", "--title-id is a hexadecimal number, not %r" % digits) from None


def main(argv=None):
    """Runs one command; what goes wrong is one line for the app to read."""
    args = parser().parse_args(argv)
    wrong = None
    try:
        title = chosen_title(args)
        with Nup(args.file) as nup:
            COMMANDS[args.cmd](nup, args, title)
    except (Error, OSError) as e:
        wrong = os_error(e) if isinstance(e, OSError) else "%s: %s" % (e.code, e.text)
    if wrong:
        say("error: " + wrong)
    return int(wrong is not None)


if __name__ == "__main__":
    sys.exit(main())
