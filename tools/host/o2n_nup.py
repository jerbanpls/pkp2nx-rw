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

Nothing is read through the table of contents before it was checked (SPEC 6.1):
its SHA-256, every record's bounds, names that cannot be paths, and folders
that form a tree. Some versions of the reference packer wrote metadata type
numbers one too low; both numberings are read.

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
import hashlib
import json
import mmap
import os
import shutil
import struct
import sys
import time

try:
    from compression import zstd
except ImportError:
    try:
        from backports import zstd
    except ImportError:
        zstd = None

# The container's records (SPEC sections 3 and 4).
SUPER = struct.Struct("<4sHHQQ32sQQII16s32s")  # header, 0x80
TOC = struct.Struct("<4sIQQQQQ")               # table of contents, 0x30
PKG = struct.Struct("<QIIIIBBHIQI20x")         # package, 0x40
DIR = struct.Struct("<IIIIQ")                  # folder, 0x18
FILE = struct.Struct("<IIQQQ32sBBH12x")        # file, 0x50
TLV = struct.Struct("<HHI")                    # metadata record head
NO_DIR = 0xFFFFFFFF
RAW, ZSTD = 0, 1  # codecs

BASE, UPDATE, ADDON = 0, 1, 2
KINDS = ("base", "update", "addon", "addon_update", "system")
GAME_KINDS = (BASE, UPDATE)
STANDALONE = 1  # package flag: an update packed without its base game

# Metadata record types (SPEC section 5).
T_NPDM, T_NACP, T_ICON, T_DISPLAY, T_NAME, T_BUILD_ID = 1, 2, 3, 4, 5, 7
NACP_SIZE = 0x4000

ARTIFACTS = {b".listing"}  # left by dump tools, not game files (SPEC 6.3)
PART = ".o2n-part"
MARKER = ".o2n-nup.json"
CHUNK = 4 * 2 ** 20
ROOM_MARGIN = 64 * 2 ** 20  # free space to leave
PROGRESS_EVERY = 0.25  # seconds


class Error(Exception):
    def __init__(self, code, text):
        super().__init__(text)
        self.code = code
        self.text = text


def damaged(text):
    return Error("bad_nup", text)


def say(text):
    print("o2n_nup: " + text, flush=True)


def gib(count):
    return "%.2f GiB" % (count / 2 ** 30)


def host_path(folder, parts):
    """folder plus the container's (bytes) names."""
    return os.path.join(folder, *(p.decode("utf-8", "surrogateescape") for p in parts))


# --- What metadata records hold ------------------------------------------------

def is_image(value):
    """A JPEG or PNG."""
    return value is not None and (value.startswith(b"\xff\xd8") or value.startswith(b"\x89PNG"))


def is_npdm(value):
    return value is not None and value.startswith(b"META") and len(value) >= 0x80


def is_nacp(value):
    return value is not None and len(value) == NACP_SIZE and not is_image(value)


def program_id(npdm):
    """The program ID in an NPDM's ACI0 part, or None."""
    if not is_npdm(npdm):
        return None
    aci = struct.unpack_from("<I", npdm, 0x70)[0]
    if aci + 0x18 > len(npdm) or npdm[aci:aci + 4] != b"ACI0":
        return None
    return struct.unpack_from("<Q", npdm, aci + 0x10)[0]


def shifted(records):
    """Whether these records are numbered one too low. Recognisable content
    under one of the two numbers decides; failing that, a type 0 or a build ID
    of the wrong length gives it away."""
    for matches, kind in ((is_image, T_ICON), (is_npdm, T_NPDM), (is_nacp, T_NACP)):
        low = matches(records.get(kind - 1))
        if low != matches(records.get(kind)):
            return low
    build_id = records.get(T_BUILD_ID)
    return 0 in records or (build_id is not None and len(build_id) != 32)


# --- The container ---------------------------------------------------------------

class Package:
    def __init__(self, nup, index, record):
        (self.title_id, self.root, self.exefs, self.romfs, self.version, self.kind,
         self.flags, reserved, reserved2, self.meta_off, self.meta_size) = record
        self.nup = nup
        self.index = index
        if self.kind >= len(KINDS):
            raise damaged("package %d is of an unknown kind %d" % (index, self.kind))
        if reserved or reserved2 or self.flags & ~STANDALONE:
            raise damaged("package %d has reserved fields set" % index)
        self._meta = None

    def _read_meta(self):
        block = self.nup.mm[self.meta_off:self.meta_off + self.meta_size]
        records = {}
        at = 0
        while at + TLV.size <= len(block):
            kind, _reserved, length = TLV.unpack_from(block, at)
            at += TLV.size
            if at + length > len(block):
                raise damaged("package %d: a meta record runs past its block" % self.index)
            records.setdefault(kind, bytes(block[at:at + length]))
            at += length
        if shifted(records):
            return {kind + 1: value for kind, value in records.items()}
        return records

    def meta(self):
        """{type: payload of its first record}, numbered as in the SPEC."""
        if self._meta is None:
            self._meta = self._read_meta()
        return self._meta

    def text(self, kind):
        value = self.meta().get(kind)
        if value is None or is_image(value):
            return ""
        return value.decode("utf-8", "replace").strip("\0").strip()

    def npdm(self):
        """exefs/main.npdm if it can be read here, else the metadata's."""
        if self.exefs != NO_DIR:
            found = self.nup.child(self.exefs, b"main.npdm")
            if found is not None and (self.nup.files[found][5] == RAW or zstd is not None):
                return self.nup.read(found)
        return self.meta().get(T_NPDM)

    def program_id(self):
        return program_id(self.npdm())

    def bytes(self):
        return sum(self.nup.tree_bytes(d) for d in (self.exefs, self.romfs) if d != NO_DIR)

    def empty(self):
        return self.nup.tree_bytes(self.root) == 0

    def what(self):
        if self.kind == ADDON:
            return "add-on %016x" % self.title_id
        return "update %d" % self.version if self.kind == UPDATE else "base game"

    def rel(self):
        """Its folder below the output folder."""
        if self.kind == ADDON:
            return os.path.join("aoc", "%016x" % self.title_id)
        return os.path.join("updates", str(self.version)) if self.kind == UPDATE else "base"


class Nup:
    """A container that passed the checks of SPEC 6.1."""

    def __init__(self, path):
        self.path = path
        try:
            with open(path, "rb") as f:
                self.mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
        except ValueError:  # mmap refuses an empty file
            raise damaged("%s is empty" % path) from None
        except OSError as e:
            raise Error("no_file", "%s: %s" % (path, e.strerror or e)) from None
        try:
            toc = self._read_header()
            self._read_toc(toc)
            self._check_tree()
        except BaseException:
            self.close()
            raise
        self._sizes = {}

    def close(self):
        self.mm.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def _read_header(self):
        """Checks the header and returns the checked table of contents."""
        mm = self.mm
        if len(mm) < SUPER.size or mm[:3] != b"NUP":
            raise damaged("%s is not a NUP file" % self.path)
        (magic, header_size, _minor, toc_off, toc_size, toc_sha, self.blob, file_size,
         self.npackages, flags, self.uuid, _reserved) = SUPER.unpack_from(mm)
        if magic[3] != 1:
            raise damaged("NUP format version %d; this reads version 1" % magic[3])
        if header_size < SUPER.size or toc_off != header_size or flags:
            raise damaged("unsupported NUP header")
        if file_size != len(mm):
            raise damaged("the file has %d bytes, its header says %d (copied only in part?)"
                          % (len(mm), file_size))
        if self.blob % 16 or not toc_off + toc_size <= self.blob <= file_size:
            raise damaged("the table of contents and the data overlap")
        toc = mm[toc_off:toc_off + toc_size]
        if hashlib.sha256(toc).digest() != toc_sha:
            raise damaged("the table of contents does not match its SHA-256 (damaged file)")
        self.toc_sha = toc_sha.hex()
        return toc

    def _read_toc(self, toc):
        malformed = damaged("malformed table of contents")
        if len(toc) < TOC.size:
            raise malformed
        magic, npackages, ndirs, nfiles, pool_off, pool_size, _reserved = TOC.unpack_from(toc)
        records = TOC.size + npackages * PKG.size + ndirs * DIR.size + nfiles * FILE.size
        if (magic != b"TOC\x01" or npackages != self.npackages or not npackages
                or len(toc) < records or pool_off < records
                or pool_off + pool_size > len(toc) or (pool_off - records) % 4):
            raise malformed
        pool = toc[pool_off:pool_off + pool_size]

        def name(offset, length):
            if offset + length > len(pool):
                raise damaged("a name lies outside the string pool")
            return pool[offset:offset + length]

        at = TOC.size
        self.packages = []
        for index in range(npackages):
            self.packages.append(Package(self, index, PKG.unpack_from(toc, at)))
            at += PKG.size
        self.ndirs = ndirs
        self.dirs = []  # (name, first child slot, child count)
        for _ in range(ndirs):
            name_off, name_len, first, count, _reserved = DIR.unpack_from(toc, at)
            self.dirs.append((name(name_off, name_len), first, count))
            at += DIR.size
        self.files = []  # (name, size, sha256, data offset, stored size, codec)
        for _ in range(nfiles):
            self.files.append(self._file_record(toc, at, name))
            at += FILE.size
        self.slots = struct.unpack_from("<%dI" % ((pool_off - at) // 4), toc, at)
        for dir_name, first, count in self.dirs:
            if first + count > len(self.slots):
                raise damaged("folder %r lies outside the table" % dir_name)
        for package in self.packages:
            outside = package.root >= ndirs
            outside |= any(d != NO_DIR and d >= ndirs for d in (package.exefs, package.romfs))
            outside |= bool(package.meta_size) and \
                package.meta_off + package.meta_size > len(self.mm)
            if outside:
                raise damaged("package %d lies outside the file" % package.index)

    def _file_record(self, toc, at, name):
        (name_off, name_len, size, offset, stored, sha, codec, codec_flags,
         _reserved) = FILE.unpack_from(toc, at)
        file_name = name(name_off, name_len)
        if codec not in (RAW, ZSTD) or codec_flags:
            raise damaged("%r uses codec %d; this reads raw and zstd" % (file_name, codec))
        if not size:
            if offset or stored or codec:
                raise damaged("the empty file %r has data" % file_name)
        elif (offset < self.blob or offset + stored > len(self.mm) or offset % 16
              or not stored or (codec == RAW and stored != size)):
            raise damaged("%r lies outside the file" % file_name)
        return file_name, size, sha, offset, stored, codec

    def _check_tree(self):
        """Every slot names a node with a plain name that is unique in its
        folder; a folder has at most one parent and is never above itself."""
        nodes = self.ndirs + len(self.files)
        parents = [None] * self.ndirs
        # Windows and macOS do not tell names apart by case.
        fold = os.name == "nt" or sys.platform == "darwin"
        note = (" (as names that differ only in case, which this system's files do not tell "
                "apart)") if fold else ""
        for folder, (folder_name, first, count) in enumerate(self.dirs):
            seen = set()
            for node in self.slots[first:first + count]:
                if node >= nodes:
                    raise damaged("folder %r names node %d, which is not there"
                                  % (folder_name, node))
                is_folder = node < self.ndirs
                name = self.dirs[node][0] if is_folder else self.files[node - self.ndirs][0]
                if name in (b"", b".", b"..") or any(c in name for c in (b"/", b"\\", b"\0")):
                    raise damaged("%r in folder %r is not a plain name" % (name, folder_name))
                key = name.lower() if fold else name
                if key in seen:
                    raise damaged("folder %r holds %r twice%s" % (folder_name, name, note))
                seen.add(key)
                if is_folder:
                    if parents[node] is not None or node == folder:
                        raise damaged("folder %r is reached twice (damaged file)" % name)
                    parents[node] = folder
        for folder in range(self.ndirs):
            above = set()
            at = folder
            while at is not None:
                if at in above:
                    raise damaged("folder %r contains itself (damaged file)"
                                  % self.dirs[folder][0])
                above.add(at)
                at = parents[at]

    # ---- reading the tree ----

    def children(self, folder):
        """(name, is a folder, index) of each entry, dump tool files left out."""
        _name, first, count = self.dirs[folder]
        entries = []
        for node in self.slots[first:first + count]:
            if node < self.ndirs:
                entries.append((self.dirs[node][0], True, node))
                continue
            index = node - self.ndirs
            if self.files[index][0] not in ARTIFACTS:
                entries.append((self.files[index][0], False, index))
        return entries

    def child(self, folder, name):
        """The index of the file `name` in the folder, or None."""
        for entry_name, is_folder, index in self.children(folder):
            if entry_name == name and not is_folder:
                return index
        return None

    def _entries(self, folder, prefix):
        """(path parts, is a folder, index) of everything below the folder."""
        waiting = [(folder, prefix)]
        while waiting:
            current, parts = waiting.pop()
            for name, is_folder, index in self.children(current):
                path = parts + (name,)
                yield path, is_folder, index
                if is_folder:
                    waiting.append((index, path))

    def walk(self, folder, prefix=()):
        """(path parts, file index) of every file below the folder."""
        return ((path, i) for path, is_folder, i in self._entries(folder, prefix)
                if not is_folder)

    def walk_dirs(self, folder, prefix=()):
        """The path parts of every folder below the folder, empty ones too."""
        return (path for path, is_folder, _i in self._entries(folder, prefix) if is_folder)

    def tree_bytes(self, folder):
        total = self._sizes.get(folder)
        if total is None:
            total = self._sizes[folder] = sum(self.files[i][1] for _, i in self.walk(folder))
        return total

    # ---- reading files ----

    def _stored(self, offset, length):
        """The stored bytes of a file, in pieces that are not copies."""
        end = offset + length
        with memoryview(self.mm) as whole:
            for start in range(offset, end, CHUNK):
                with whole[start:min(start + CHUNK, end)] as piece:
                    yield piece

    def _unpacked(self, unpacker, offset, length):
        """The decompressed pieces of one zstd frame stored at offset."""
        with contextlib.closing(self._stored(offset, length)) as stored:
            for piece in stored:
                yield unpacker.decompress(piece, CHUNK)
                while not (unpacker.eof or unpacker.needs_input):
                    yield unpacker.decompress(b"", CHUNK)
                if unpacker.eof:
                    break

    def copy(self, index, out, tick=None):
        """Writes a file to `out` and checks its size and SHA-256. tick is
        called with the bytes written so far."""
        name, size, sha, offset, stored, codec = self.files[index]
        unpacker = None
        if codec == ZSTD and size:
            if zstd is None:
                raise Error("no_zstd", "reading this NUP needs Python's zstd module: Python "
                            "3.14, or the backports.zstd package")
            unpacker = zstd.ZstdDecompressor()
            pieces = self._unpacked(unpacker, offset, stored)
            failures = (zstd.ZstdError, EOFError)
        else:
            pieces = self._stored(offset, stored)
            failures = ()
        digest = hashlib.sha256()
        written = 0
        # Closed on every way out: the pieces are views of the mapped file,
        # which cannot be closed while one is held.
        with contextlib.closing(pieces):
            try:
                for data in pieces:
                    digest.update(data)
                    out.write(data)
                    written += len(data)
                    if unpacker and written > size:
                        raise damaged("%r is longer than its size" % name)
                    if tick:
                        tick(written)
            except failures as e:
                raise damaged("%r: %s (damaged file)" % (name, e)) from None
        cut_short = unpacker is not None and not unpacker.eof
        if cut_short or written != size or digest.digest() != sha:
            raise damaged("%s does not match its size or SHA-256 (damaged file)"
                          % name.decode("utf-8", "replace"))
        return written

    def read(self, index):
        class Buffer(bytearray):
            write = bytearray.extend
        data = Buffer()
        self.copy(index, data)
        return bytes(data)

    # ---- what it holds ----

    def real(self):
        """Packages with a game version: updates, and base games that have
        files (a base record without files means there is no base game)."""
        return [p for p in self.packages
                if p.kind == UPDATE or (p.kind == BASE and not p.empty())]

    def label(self):
        """(name, display version): the base game's, else the first package's."""
        package = next((p for p in self.packages if p.kind == BASE), self.packages[0])
        return package.text(T_NAME), package.text(T_DISPLAY)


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
    if not mine:
        name = nup.label()[0]
        raise Error("other_game", "this NUP holds another game" +
                    (" (%s)" % name if name else ""))
    return mine + nameless_bases if len(nameless_bases) == 1 else mine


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
    base = bases[0] if bases else None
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
    if updates:
        return updates[-1], base
    if base:
        return base, None
    raise Error("no_package", "%s holds no game, only DLC" % this)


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
    if os.path.isdir(path) and not os.path.islink(path):
        raise Error("exists", "%s is a folder" % path)
    try:
        with open(path + PART, "wb") as f:
            nup.copy(index, f, progress.tick)
    except BaseException:
        try:
            os.remove(path + PART)
        except OSError:
            pass
        raise
    os.replace(path + PART, path)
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


def main(argv=None):
    args = parser().parse_args(argv)
    try:
        title_id = None
        if getattr(args, "title_id", None):
            try:
                title_id = int(args.title_id, 16)
            except ValueError:
                raise Error("usage", "--title-id takes 16 hex digits") from None
        with Nup(args.file) as nup:
            COMMANDS[args.cmd](nup, args, title_id)
    except Error as e:
        say("error: %s: %s" % (e.code, e.text))
        return 1
    except OSError as e:
        say(os_error_line(e))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
