#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Turns a dump's romfs folder into a packed RomFS for the SD card.

usage: o2n_romfs_pack.py <romfs folder> <out folder>

Copying many thousands of small files to a card is slow, above all over USB.
The pack is the same data as a handful of files plus one index, which the
console reads once instead of looking through every folder. The layout is
described in include/o2n/romfs.h ("A packed RomFS"). sdftp.py push-romfs
makes a pack by itself when it needs one.

In the out folder:
  0, 1, ...        the data, in pieces small enough for FAT32
  index            which file is where; written after all pieces, so a pack
                   without it is an unfinished one
  .o2n-pack.json   what the pack was made from; when the romfs folder has not
                   changed since, nothing is written

A pack is game data from your own dump. Keep it out of the source tree.
Exit code: 0 fine, 1 failed, 2 wrong command line.
"""

import argparse
import contextlib
import hashlib
import json
import os
import struct
import sys
from collections import namedtuple

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from o2n_place import put_in_place  # noqa: E402

# The format's numbers; include/o2n/romfs.h has the same ones.
INDEX_MAGIC = b"O2NRPAK1"
INDEX_NAME = "index"
IS_FOLDER = 1
MOST_ENTRIES = 1 << 20
MOST_PARTS = 64
PATH_LIMIT = 0x300        # with the ending NUL of the console's string

HEAD = struct.Struct("<8sIIQ")
PLACE = struct.Struct("<QQHH")

PART_BYTES = 0xFFFF0000   # sdftp.py cuts big files at the same size
RECORD_NAME = ".o2n-pack.json"
UNFINISHED = ".o2n-part"
COPY_BYTES = 8 << 20

Entry = namedtuple("Entry", "path size date folder")
Plan = namedtuple("Plan", "entries offsets total parts")


class Error(Exception):
    """The folder cannot be packed, or a pack cannot be read."""


def up(value, step):
    return value + -value % step


def parts_text(count):
    return "%d part" % count if count == 1 else "%d parts" % count


# ---- what goes in ----

def list_folder(root):
    """An Entry for each file, and for each folder that holds nothing."""
    if not os.path.isdir(root):  # os.walk would find nothing and say nothing
        raise Error(root + " is not a folder")
    found = []

    def note(full, folder):
        info = os.stat(full)
        name = os.path.relpath(full, root).replace(os.sep, "/")
        found.append(Entry(name, 0 if folder else info.st_size, info.st_mtime_ns, folder))

    for here, folders, files in os.walk(root):
        for name in files:
            note(os.path.join(here, name), False)
        if not (folders or files or os.path.samefile(here, root)):
            note(here, True)
    found.sort(key=lambda entry: entry.path)

    for entry in found:
        length = len(entry.path.encode("utf-8"))
        if length >= PATH_LIMIT:
            raise Error("%s: the path is %d bytes, a RomFS path at most %d" % (
                entry.path, length, PATH_LIMIT - 1))
    if len(found) > MOST_ENTRIES:
        raise Error("%d files and folders, a packed RomFS holds at most %d" % (
            len(found), MOST_ENTRIES))
    return found


def make_plan(entries):
    """Gives every file its place in the data and cuts the data into parts."""
    offsets, end = [], 0
    for entry in entries:
        if entry.folder:
            offsets.append(0)
        else:
            offsets.append(up(end, 16))
            end = offsets[-1] + entry.size
    total = end if end > 16 else 16   # there is always a part, never an empty one
    whole, rest = divmod(total, PART_BYTES)
    parts = [PART_BYTES] * whole + ([rest] if rest else [])
    if len(parts) > MOST_PARTS:
        raise Error("%d parts of data, the runtime reads at most %d" % (len(parts), MOST_PARTS))
    return Plan(entries, offsets, total, parts)


def fingerprint(entries):
    """Changes when a file's name, size or date does. Kept in the record of
    packs people already have: a different text here would pack them again."""
    return hashlib.sha256(b"".join(
        b"%s\0%d\0%d\0%d\n" % (e.path.encode("utf-8"), e.size, e.date, e.folder)
        for e in entries)).hexdigest()


# ---- what comes out ----

def data_pieces(root, plan):
    """The pack's data from start to end, in pieces: the files with zeros
    between them."""
    at = 0
    for entry, offset in zip(plan.entries, plan.offsets):
        if entry.folder:
            continue
        path = os.path.join(root, entry.path)
        with open(path, "rb") as f:
            if offset > at:
                yield bytes(offset - at)
            left = entry.size
            while left:
                piece = f.read(min(left, COPY_BYTES))
                if not piece:
                    raise Error("%s changed while it was packed" % path)
                left -= len(piece)
                yield piece
        at = offset + entry.size
    if plan.total > at:
        yield bytes(plan.total - at)


def index_data(plan):
    data = bytearray(HEAD.pack(INDEX_MAGIC, len(plan.entries), len(plan.parts), plan.total))
    data += struct.pack("<%dQ" % len(plan.parts), *plan.parts)
    for entry, offset in zip(plan.entries, plan.offsets):
        path = entry.path.encode("utf-8")
        data += bytes(up(len(data), 8) - len(data))
        data += PLACE.pack(offset, entry.size, IS_FOLDER if entry.folder else 0, len(path)) + path
    return data


class Pack:
    """The folder of a pack on this computer. `log` is told what is written."""

    def __init__(self, folder, log=print):
        self.folder, self.log = folder, log
        self.index = os.path.join(folder, INDEX_NAME)
        self.record = os.path.join(folder, RECORD_NAME)

    def update(self, src):
        """Makes this the pack of the folder src. Returns the sizes of its
        parts and whether anything had to be written."""
        plan = make_plan(list_folder(src))
        made_from = {"source": os.path.abspath(src), "tree": fingerprint(plan.entries),
                     "parts": plan.parts}
        if self.holds(made_from):
            return plan.parts, False
        self.clear()
        self.log("romfs pack: %d files, %.2f GiB -> %s (%s)" % (
            sum(not entry.folder for entry in plan.entries), plan.total / 2**30, self.folder,
            parts_text(len(plan.parts))))
        self.write_parts(plan, data_pieces(src, plan))
        self.finish(plan, made_from)
        return plan.parts, True

    def holds(self, wanted):
        """Whether the finished pack for this record is here already, made
        from whichever folder."""
        noted = None
        with contextlib.suppress(OSError, ValueError), open(self.record) as f:
            noted = json.load(f)
        if not isinstance(noted, dict) or \
                any(noted.get(name) != wanted[name] for name in ("tree", "parts")):
            return False

        def size(path):
            return os.path.getsize(path) if os.path.isfile(path) else -1

        return size(self.index) >= 0 and all(
            size(os.path.join(self.folder, str(number))) == want
            for number, want in enumerate(wanted["parts"]))

    def clear(self):
        """Ends what the folder says of the pack before: an old index must not
        name new parts."""
        os.makedirs(self.folder, exist_ok=True)
        for old in (self.index, self.record):
            if os.path.lexists(old):
                os.remove(old)

    def write_parts(self, plan, pieces):
        waiting = memoryview(b"")
        for number, size in enumerate(plan.parts):
            final = os.path.join(self.folder, str(number))
            with open(final + UNFINISHED, "wb") as f:
                room = size
                while room:
                    if not waiting:
                        waiting = memoryview(next(pieces))
                    f.write(waiting[:room])
                    taken = min(room, len(waiting))
                    waiting, room = waiting[taken:], room - taken
            put_in_place(final + UNFINISHED, final)
            self.log("romfs pack: part %d done (%d of %d)" % (number, number + 1, len(plan.parts)))

    def finish(self, plan, made_from):
        """The parts are there: the rest of a larger pack goes, then come the
        index and, last, the record."""
        for name in os.listdir(self.folder):
            if name.isdigit() and int(name) >= len(plan.parts):
                os.remove(os.path.join(self.folder, name))
        with open(self.index + UNFINISHED, "wb") as f:
            f.write(index_data(plan))
        put_in_place(self.index + UNFINISHED, self.index)
        with open(self.record, "w") as f:
            json.dump(made_from, f)


# ---- reading ----

def check_index(data, path):
    """The part sizes and the entries (path, offset, size, is a folder) that
    the bytes of an index hold. It refuses what the console refuses; `path`
    names the file in the error."""
    def need(good, text):
        if not good:
            raise Error("%s: %s" % (path, text))

    need(len(data) >= HEAD.size and data.startswith(INDEX_MAGIC), "not a packed RomFS index")
    _magic, count, nparts, total = HEAD.unpack_from(data)
    at = HEAD.size + 8 * nparts
    need(1 <= nparts <= MOST_PARTS and count <= MOST_ENTRIES and at <= len(data),
         "bad counts")
    parts = list(struct.unpack_from("<%dQ" % nparts, data, HEAD.size))
    need(all(0 < size < 2**32 for size in parts) and sum(parts) == total,
         "the part sizes do not add up")

    entries = []
    for number in range(count):
        at = up(at, 8)
        need(at + PLACE.size <= len(data), "entry %d is cut short" % number)
        offset, size, flags, length = PLACE.unpack_from(data, at)
        at += PLACE.size
        name = data[at:at + length]
        at += length
        good = 0 < length == len(name) and flags in (0, IS_FOLDER)
        need(good and (offset + size <= total if not flags else offset == size == 0),
             "entry %d is damaged" % number)
        entries.append((name.decode("utf-8"), offset, size, flags == IS_FOLDER))
    need(at == len(data), "bytes after the last entry")
    return parts, entries


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("romfs", help="the dump's romfs folder")
    parser.add_argument("out", help="the folder to put the pack in")
    where = parser.parse_args()
    try:
        parts, written = Pack(where.out).update(where.romfs)
    except (OSError, Error) as problem:
        sys.stderr.write("o2n_romfs_pack: error: %s\n" % problem)
        return 1
    if written:
        return 0
    print("romfs pack: %s is up to date (%s)" % (where.out, parts_text(len(parts))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
