# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Unreal Engine .pak archives, versions 10 and 11, and the version 2 shader
archives (.ushaderbytecode) stored in them without pak compression.

The pak ends in a footer (magic, version, index offset, length and hash, an
"encrypted" byte before the magic). The index names a directory index and a
block of packed entries. A shader archive is its hash tables, then a table of
17-byte entries (u64 offset, u32 stored length, u32 length, u8) and the code.
"""
import os
import struct
from typing import NamedTuple

from shaderfind import blob
from shaderfind.codec import lz4_block
from shaderfind.compiled import BNSH_MAGIC, GLSLC_MAGIC
from shaderfind.koei import mapped
from shaderfind.nvn2 import CODE_LENGTH, HEADER, MAGIC as CONTROL_MAGIC, OWN_LENGTH, u32
from shaderfind.split import cut

MAGIC = b"\xe1\x12\x6f\x5a"
SPLIT_FROM = 16 << 20
ENTRY = struct.Struct("<QIIB")
ENTRY_HEADER = 0x35            # before the data of an uncompressed file


class Archive(NamedTuple):
    name: str
    table: int                 # where the shader entries are
    count: int
    payload: int               # where their offsets count from
    end: int


class Cursor:
    """Reads forward through data[start:end] without copying it out."""

    def __init__(self, data, start, end):
        if not 0 <= start <= end <= len(data):
            raise ValueError("Unreal pak with a part outside the file")
        self.data, self.at, self.end = data, start, end

    def take(self, size):
        """Steps over size bytes and gives where they started."""
        start = self.at
        if start + size > self.end:
            raise ValueError("Unreal pak with a table that is cut short")
        self.at = start + size
        return start

    def read(self, form):
        return struct.unpack_from(form, self.data, self.take(struct.calcsize(form)))

    def number(self, form="<I"):
        return self.read(form)[0]

    def text(self):
        """An FString: its length (negative: UTF-16), then the characters."""
        length = self.number("<i")
        size, encoding = (-2 * length, "utf-16-le") if length < 0 else (length, "utf-8")
        start = self.take(size)
        return self.data[start:self.at].decode(encoding).removesuffix("\0")


def footer_at(data):
    """Where the footer's magic is, or -1. The footer is the file's end and its
    length depends on the version."""
    return data.rfind(MAGIC, max(1, len(data) - 256), max(1, len(data) - 4))


def shader_archive(data, start, end, name):
    cursor = Cursor(data, start, end)
    version = cursor.number()
    if version != 2:
        raise ValueError("Unreal shader archive of version %d (only 2 is read)" % version)
    for width in (20, 20, 16):      # map hashes, shader hashes, map entries
        cursor.take(cursor.number() * width)
    count = cursor.number()
    table = cursor.take(count * ENTRY.size)
    for width in (16, 4):           # preload entries, shader indices
        cursor.take(cursor.number() * width)
    return Archive(name, table, count, cursor.at, end)


def _stored_file(data, packed, packed_size, offset, name, limit):
    """The shader archive whose packed entry is at packed + offset."""
    cursor = Cursor(data, packed + offset, packed + packed_size)
    flags = cursor.number()
    method = flags >> 23 & 0x3f
    if flags & 0x3f == 0x3f:        # the block size is stored in full
        cursor.take(4)
    at = cursor.number("<I" if flags & 1 << 31 else "<Q")
    size = cursor.number("<I" if flags & 1 << 30 else "<Q")
    if flags & 1 << 22:
        raise ValueError("Unreal shader archive that is encrypted")
    if method:
        raise ValueError("unsupported Unreal pak shader archive compression %d" % method)
    start = at + ENTRY_HEADER
    if start + size > limit:
        raise ValueError("Unreal shader archive outside the pak's data")
    return shader_archive(data, start, start + size, name)


def archives(data, footer):
    """The shader archives in directory order, a reason (str) for each one
    that cannot be read. ValueError when the pak's index cannot."""
    cursor = Cursor(data, footer + len(MAGIC), len(data))
    version = cursor.number()
    if version not in (10, 11):     # 8 and 9 index differently
        raise ValueError("Unreal pak of version %d (only 10 and 11 are read)" % version)
    limit = footer - 1
    if data[limit]:
        raise ValueError("Unreal pak with an encrypted index")
    at, size, _ = cursor.read("<QQ20s")
    if at + size > limit:
        raise ValueError("Unreal pak whose index is cut short")
    index = Cursor(data, at, at + size)
    index.text()                    # mount point
    _, _, path_hashes = index.read("<IQI")
    if path_hashes:
        index.take(36)
    if not index.number():
        raise ValueError("Unreal pak without a list of its folders")
    at, size, _ = index.read("<QQ20s")
    packed_size = index.number()
    packed = index.take(packed_size)
    if at + size > limit:
        raise ValueError("Unreal pak whose list of folders is cut short")
    listing = Cursor(data, at, at + size)
    for _ in range(listing.number()):
        folder = listing.text()
        for _ in range(listing.number()):
            name = listing.text()
            offset = listing.number("<i")
            if offset < 0 or not name.lower().endswith(".ushaderbytecode"):
                continue
            try:
                yield _stored_file(data, packed, packed_size, offset, folder + name, limit)
            except ValueError as e:
                yield str(e)


def _lslgs(data, label, out):
    """An LSLGS record: code and control section, each behind its length."""
    at = data.find(CONTROL_MAGIC, 4)
    while 0 <= at <= len(data) - HEADER:
        control_size, code_size = u32(data, at + OWN_LENGTH), u32(data, at + CODE_LENGTH)
        code_at = at - 4 - code_size
        if (HEADER <= control_size <= len(data) - at and code_at >= 4
                and u32(data, at - 4) == control_size and u32(data, code_at - 4) == code_size):
            out.add(label, data[at:at + control_size], data[code_at:at - 4])
            return
        at = data.find(CONTROL_MAGIC, at + len(CONTROL_MAGIC))
    out.skipped["invalid LSLGS shader bounds"] += 1


def _shaders(data, label, out, archive, numbers):
    # The label is a cell of shaders.tsv: a tab or line end in the name would break it.
    source = "%s#%s" % (label, archive.name.encode("unicode_escape").decode("ascii"))
    for number in numbers:
        offset, stored, length, _ = ENTRY.unpack_from(data, archive.table + number * ENTRY.size)
        start = archive.payload + offset
        if start + stored > archive.end:
            out.skipped["Unreal shader entry outside the archive"] += 1
            continue
        shader = data[start:start + stored]
        if stored != length:
            try:
                shader = lz4_block(shader, length)
            except Exception:
                out.skipped["Unreal shader entry LZ4 decompression failed"] += 1
                continue
            if len(shader) != length:
                out.skipped["Unreal shader entry size mismatch"] += 1
                continue
        where = "%s[%d]" % (source, number)
        if shader.startswith(b"LSLGS"):
            _lslgs(shader, where, out)
        if GLSLC_MAGIC in shader or BNSH_MAGIC in shader:
            blob.scan(shader, where, out)


def scan(data, label, out, found, chosen=None):
    """The shaders numbered in chosen (a range over all archives' entries, in
    which an unreadable archive takes one number), or all of them."""
    first = 0
    for archive in found:
        if chosen is not None and chosen.stop <= first:
            break
        here = range(1 if isinstance(archive, str) else archive.count)
        slots = len(here)
        if chosen is not None:
            here = here[max(0, chosen.start - first):max(0, chosen.stop - first)]
        first += slots
        if not here:
            continue
        if isinstance(archive, str):
            out.skipped[archive] += 1
        else:
            _shaders(data, label, out, archive, here)


def _weights(data, found):
    for archive in found:
        if isinstance(archive, str):
            yield 0
        else:
            for number in range(archive.count):
                _, stored, length, _ = ENTRY.unpack_from(data, archive.table + number * ENTRY.size)
                yield max(stored, length)


def jobs(path, label, parts=12):
    """A large pak cut into jobs by shader size; None to read it as one."""
    if parts < 2 or os.path.getsize(path) < SPLIT_FROM:
        return None
    with open(path, "rb") as f, mapped(f) as data:
        footer = footer_at(data)
        if footer < 0:
            return None
        try:
            found = tuple(archives(data, footer))
        except ValueError:
            return None
        weights = list(_weights(data, found))
    if not sum(weights):
        return None
    made = [(path, "%s[%d]" % (label, number), ("ue", found, run), weight)
            for number, (run, weight) in enumerate(cut(weights, parts))]
    return made if len(made) > 1 else None
