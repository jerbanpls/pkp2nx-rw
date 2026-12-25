# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Capcom's RE Engine archives (KPKA 4.x .pak).

A 16-byte header (magic, u8 major, u8 minor, u16 features, u32 entry count),
then 48 bytes per entry (two name hashes, u64 offset, stored length, length,
flags, checksum). The low flags name the compression. Shaders are control and
code sections back to back inside SDF definitions, or GLSLC and BNSH files."""
import os
import struct
import zlib

from shaderfind import blob
from shaderfind.codec import zstd_decompress
from shaderfind.compiled import BNSH_MAGIC, GLSLC_MAGIC
from shaderfind.koei import mapped
from shaderfind.nvn2 import CODE_LENGTH, HEADER, MAGIC as CONTROL_MAGIC, OWN_LENGTH, u32
from shaderfind.split import cut

MAGIC = b"KPKA"
SPLIT_FROM = 16 << 20
ENTRY = struct.Struct("<IIQQQQQ")


def entries(data):
    """(offset, stored length, length, flags) of each entry that could hold a
    shader. ValueError when the file table cannot be read."""
    if len(data) < 16:
        raise ValueError("KPKA archive shorter than its header")
    _, major, minor, features, count, _ = struct.unpack_from("<4sBBHII", data)
    if major != 4:
        raise ValueError("KPKA archive of version %d.%d (only 4 is read)" % (major, minor))
    if features & 8:
        raise ValueError("KPKA archive with an encrypted file table")
    if 16 + count * ENTRY.size > len(data):
        raise ValueError("KPKA archive whose file table is cut short")
    found = []
    for number in range(count):
        _, _, at, stored, length, flags, _ = ENTRY.unpack_from(data, 16 + number * ENTRY.size)
        if length >= HEADER:
            found.append((at, stored, length, flags))
    return found


def _unpack(data, first, at, stored, flags, out):
    """One entry's bytes, or None with the reason counted."""
    if at < first or at + stored > len(data):
        out.skipped["KPKA entry outside the data area"] += 1
        return None
    method = flags & 15
    if method not in (0, 1, 2):
        out.skipped["KPKA entry (unsupported compression %d)" % method] += 1
        return None
    raw = data[at:at + stored]
    try:
        if method == 0:
            return raw
        if method == 1:
            return zlib.decompress(raw, -15)
        plain = zstd_decompress(raw)
    except Exception:  # each unpacker has its own
        out.skipped["KPKA entry (decompression failed)"] += 1
        return None
    if plain is None:
        out.skipped["zstd file (no zstd module)"] += 1
    return plain


def _sdf(data, label, out):
    """Each control section in an SDF definition, its code right after it."""
    at = data.find(CONTROL_MAGIC)
    while 0 <= at <= len(data) - HEADER:
        control_end = at + u32(data, at + OWN_LENGTH)
        end = control_end + u32(data, at + CODE_LENGTH)
        if control_end - at < HEADER or end > len(data):
            at += len(CONTROL_MAGIC)
        else:
            out.add(label, data[at:control_end], data[control_end:end])
            at = end
        at = data.find(CONTROL_MAGIC, at)


def scan(data, label, out, chosen):
    """The chosen entries (of entries()) of a mapped archive."""
    first = 16 + u32(data, 8) * ENTRY.size
    for at, stored, _, flags in chosen:
        plain = _unpack(data, first, at, stored, flags, out)
        if not plain:
            continue
        where = "%s#KPKA@%#x" % (label, at)
        if plain[:4] == b"SDF\0":
            _sdf(plain, where, out)
        if GLSLC_MAGIC in plain or BNSH_MAGIC in plain:
            blob.scan(plain, where, out)


def jobs(path, label, parts=12):
    """A large archive cut into jobs by stored size; None to read it as one."""
    if parts < 2 or os.path.getsize(path) < SPLIT_FROM:
        return None
    with open(path, "rb") as f, mapped(f) as data:
        try:
            found = entries(data)
        except ValueError:
            return None
    runs = cut([max(1, entry[1]) for entry in found], parts)
    made = [(path, "%s[%d]" % (label, number), ("kpka", tuple(found[run.start:run.stop])), weight)
            for number, (run, weight) in enumerate(runs)]
    return made if len(made) > 1 else None
