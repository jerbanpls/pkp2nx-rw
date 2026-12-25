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
from pathlib import Path

STOCK_UAM_TEXT = b"built without Ounce2NX's uam"  # app/Makefile, nvn_upscale.c

NSO_HEADER = 0x100
LZ4_MORE = 15     # a length in a token that goes on in the bytes after it
LZ4_MATCH = 4     # the shortest match, not counted in its length


def _pieces(block):
    """Cuts an LZ4 block into (plain bytes, distance, count): bytes to take as
    they are, then `count` to copy from `distance` before the end. The last
    piece has nothing to copy, and None for both."""
    at = 0

    def length(first):
        nonlocal at
        total, last = first, 255 if first == LZ4_MORE else 0
        while last == 255:
            last = block[at]
            total += last
            at += 1
        return total

    while at < len(block):
        token = block[at]
        at += 1
        end = length(token >> 4) + at
        plain, at = block[at:end], end
        if at >= len(block):
            yield plain, None, None
            return
        distance = block[at] + 256 * block[at + 1]
        at += 2
        yield plain, distance, length(token & 15) + LZ4_MATCH


def lz4_block(block, size):
    """The `size` bytes an LZ4 block unpacks to. ValueError if it does not;
    IndexError for a block cut off in the middle of a match."""
    out = bytearray()
    for plain, distance, count in _pieces(block):
        out += plain
        if distance is None:
            break
        if not 0 < distance <= len(out):
            raise ValueError("an LZ4 block copies from %d bytes back, but has only %d so far"
                             % (distance, len(out)))
        start = len(out) - distance
        piece = out[start:start + count]
        if distance < count:  # it reaches into itself: a pattern that repeats
            piece = (piece * (count // distance + 1))[:count]
        out += piece
    if len(out) != size:
        raise ValueError("an LZ4 block gave %d bytes, not %d" % (len(out), size))
    return bytes(out)


def nso_segments(path):
    """An NSO's text, ro and data, unpacked, one after the other."""
    nso = Path(path).read_bytes()
    if len(nso) < NSO_HEADER or not nso.startswith(b"NSO0"):
        raise ValueError("not an NSO")
    packed, = struct.unpack_from("<I", nso, 0xC)
    places = struct.iter_unpack("<I4xI4x", nso[0x10:0x40])  # in the file, and the size in memory
    parts = []
    for i, ((start, size), length) in enumerate(zip(places, struct.unpack_from("<3I", nso, 0x60))):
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
