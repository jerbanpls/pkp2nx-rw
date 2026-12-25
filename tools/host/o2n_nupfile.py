#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Reads and checks a NUP container (format version 1 of
https://github.com/a55uka/nup, its SPEC.md). o2n_nup.py writes dumps out of
it.

Nothing is read through the table of contents before it was checked (SPEC 6.1):
its SHA-256, every record's bounds, names that cannot be paths, and folders
that form a tree. Some versions of the reference packer wrote metadata type
numbers one too low; both numberings are read."""

import contextlib
import hashlib
import mmap
import os
import struct
import sys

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
# By number, as the app reads them; the last two are only listed, never written out.
KINDS = ("base", "update", "addon", "addon_update", "system")
STANDALONE = 1  # package flag: an update packed without its base game

# Metadata record types (SPEC section 5).
T_NPDM, T_NACP, T_ICON, T_DISPLAY, T_NAME = 1, 2, 3, 4, 5
T_BUILD_ID = 7
NACP_SIZE = 0x4000

ARTIFACTS = {b".listing"}  # left by dump tools, not game files (SPEC 6.3)
CHUNK = 4 * 2 ** 20


class Error(Exception):
    def __init__(self, code, text):
        super().__init__(text)
        self.code = code
        self.text = text


def damaged(text):
    return Error("bad_nup", text)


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
            raise Error("no_file", "%s cannot be read (%s)" % (path, e.strerror or e)) from None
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
        self.dirs = []  # (name, first slot, how many slots)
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
