# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Looks into the runtime, build/pkp2nx-game.nso: does it have its upscalers?

The upscaler shaders need the patched uam (external/bin/o2n-uam). Built with
the stock one, the runtime leaves them out and has a sentence in it that says
so. pack-game.py and build-toolkit.py look for that sentence before they put
a runtime into something a player gets. NSO segments are LZ4 blocks; only
Python's own library is used, so the desktop app needs nothing more.
"""
import struct

STOCK_UAM_TEXT = b"built without Ounce2NX's uam"  # app/Makefile, nvn_upscale.c

NSO_HEADER = 0x100
LZ4_MORE = 15     # a length in a token that goes on in the bytes after it
LZ4_MATCH = 4     # the shortest match, not counted in its length


def lz4_block(src, size):
    """The `size` bytes an LZ4 block unpacks to. ValueError if it does not;
    IndexError for a block cut off in the middle of a match."""
    out, at = bytearray(), 0

    def length(first):
        nonlocal at
        total, last = first, 255 if first == LZ4_MORE else 0
        while last == 255:
            last = src[at]
            total += last
            at += 1
        return total

    while at < len(src):
        token = src[at]
        at += 1
        plain = length(token >> 4)
        out += src[at:at + plain]
        at += plain
        if at >= len(src):
            break  # the last piece has no match
        distance = src[at] + 256 * src[at + 1]
        at += 2
        count = length(token & 15) + LZ4_MATCH
        if not 0 < distance <= len(out):
            raise ValueError("bad LZ4 offset")
        start = len(out) - distance
        piece = out[start:start + count]
        if distance < count:  # it reaches into itself: a pattern that repeats
            piece = (piece * (count // distance + 1))[:count]
        out += piece
    if len(out) != size:
        raise ValueError("LZ4 block of the wrong size")
    return bytes(out)


def nso_segments(path):
    """An NSO's text, ro and data, unpacked, one after the other."""
    with open(path, "rb") as f:
        nso = f.read()
    if len(nso) < NSO_HEADER or not nso.startswith(b"NSO0"):
        raise ValueError("not an NSO")
    packed, = struct.unpack_from("<I", nso, 0xC)
    stored = struct.unpack_from("<3I", nso, 0x60)
    parts = []
    for i, length in enumerate(stored):
        start, _address, size = struct.unpack_from("<3I", nso, 0x10 + 0x10 * i)
        part = nso[start:start + length]
        parts.append(lz4_block(part, size) if packed >> i & 1 else part)
    return b"".join(parts)


def built_with_stock_uam(path):
    """Whether the runtime at `path` lacks its upscalers, its scene FXAA and
    the filter of its DLSS stand-in. OSError or ValueError if the file cannot
    be read as an NSO."""
    try:
        image = nso_segments(path)
    except IndexError:
        raise ValueError("truncated NSO") from None
    return STOCK_UAM_TEXT in image
