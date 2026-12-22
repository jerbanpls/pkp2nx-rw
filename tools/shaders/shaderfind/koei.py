# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Koei Tecmo's containers: RDB data (.fdata, .rdb), the chunked zlib and the
LINKDATA archives."""
import mmap
import os
import struct
import zlib

from shaderfind import blob
from shaderfind.codec import lz4_block
from shaderfind.compiled import glslc

IDRK, PDRK = b"IDRK0000", b"PDRK0000"
ENTRY_HEADER = 0x30
ZLIB_FLAG, NEW_FLAG = 0x100000, 0x400000
LZ4_CHUNK = 0x4000


def mapped(f):
    return mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)


def rdb_entries(data):
    """(data start, end, flags) of each IDRK entry: magic, u64 entry length,
    u64 stored length, ..., flags at +0x2c; the stored data ends the entry.
    What is not an entry (a PDRK file header) is stepped over."""
    at = 0
    while at + ENTRY_HEADER <= len(data):
        if data[at:at + 8] != IDRK:
            at = data.find(IDRK, at)
            if at < 0:
                return
        length, stored = struct.unpack_from("<QQ", data, at + 8)
        if not length:
            return
        flags = struct.unpack_from("<I", data, at + 0x2c)[0]
        yield at + length - stored, at + length, flags
        at += length


def rdb_data(data, at, end, flags, first=0):
    """An entry's data, or only its first bytes. With neither compression flag
    it is stored. Otherwise it is chunks up to a zero length: u32 length and a
    zlib stream, or (NEW_FLAG) u16 length, 8 bytes and the stream, which is an
    LZ4 block when both flags are set."""
    if not flags & (ZLIB_FLAG | NEW_FLAG):
        return data[at:min(end, at + first) if first else end]
    lz4 = flags & ZLIB_FLAG and flags & NEW_FLAG
    width, skip = ("<H", 10) if flags & NEW_FLAG else ("<I", 4)
    pieces = []
    while at + 4 <= end:
        length = struct.unpack_from(width, data, at)[0]
        at += skip
        if not length:
            break
        if lz4:
            piece = lz4_block(data[at:at + length], LZ4_CHUNK)
        elif first:
            # The start of the stream is enough for the start of the data.
            return zlib.decompressobj().decompress(data[at:at + min(length, 1024)], first)
        else:
            piece = zlib.decompress(data[at:at + length])
        if first:
            return piece[:first]
        pieces.append(piece)
        at += length
    return b"".join(pieces)


def rdb(path, label, out):
    """The shaders of RDB data are GLSLC outputs inside G2S containers and
    system resources; no other entry is unpacked."""
    with open(path, "rb") as f, mapped(f) as data:
        for at, end, flags in rdb_entries(data):
            if rdb_data(data, at, end, flags, 4) in (b"_S2G", b"_DOK"):
                glslc(rdb_data(data, at, end, flags), "%s#IDRK@%#x" % (label, at), out)


def _align(value):
    return (value + 0x7f) & ~0x7f


def unchunk(data):
    """The chunked zlib form: u32 chunk size (a power of two from 0x10000),
    u32 chunk count, u32 full length, u32 stored length per chunk, then the
    chunks at 0x80 steps. A chunk is u32 length and a zlib stream, or plain
    when its stored length is its full one. None when data is not this."""
    if len(data) < 16:
        return None
    size, count, total = struct.unpack_from("<III", data)
    if (size < 0x10000 or size & (size - 1) or not count
            or count != (total + size - 1) // size or 12 + 4 * count > len(data)):
        return None
    at = _align(12 + 4 * count)
    pieces = []
    for number, stored in enumerate(struct.unpack_from("<%dI" % count, data, 12)):
        if at + stored > len(data):
            return None
        if stored == min(size, total - number * size):
            pieces.append(bytes(data[at:at + stored]))
        else:
            length = struct.unpack_from("<I", data, at)[0]
            try:
                pieces.append(zlib.decompress(data[at + 4:at + 4 + length]))
            except zlib.error:
                return None
        at = _align(at + stored)
    return b"".join(pieces)


def index_of(path):
    """The index file of a LINKDATA archive, or None when path is none."""
    folder, name = os.path.split(path)
    index = {"DATA1.bin": "DATA0.bin", "LINKDATA.BIN": "LINKDATA.IDX"}.get(name)
    if not index:
        if not (name.startswith("LD_") and name.endswith(".BIN")):
            return None
        index = "LI_" + name[3:-4] + ".IDX"
    index = os.path.join(folder, index)
    return index if os.path.exists(index) else None


def linkdata(path, label, out):
    """A LINKDATA archive. Its index holds 32 bytes per entry: u64 offset,
    full length, stored length, compressed."""
    with open(index_of(path), "rb") as f:
        index = f.read()
    with open(path, "rb") as f, mapped(f) as data:
        for number in range(len(index) // 32):
            at, length, stored, packed = struct.unpack_from("<4Q", index, 32 * number)
            if not length:
                continue
            entry = data[at:at + (stored if packed else length)]
            plain = unchunk(entry)
            blob.scan(entry if plain is None else plain, "%s#%d" % (label, number), out)
