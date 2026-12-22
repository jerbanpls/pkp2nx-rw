# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Decompressors several readers share: LZ4 blocks, zstd, and the back
reference copy of an LZ scheme."""

try:
    from compression import zstd as _zstd  # Python 3.14
except ImportError:
    try:
        from backports import zstd as _zstd
    except ImportError:
        _zstd = None


def zstd_decompress(data):
    """data unpacked, or None when this Python has no zstd module."""
    return _zstd.decompress(bytes(data)) if _zstd else None


def copy_back(out, distance, length):
    """Appends length bytes to out, read from distance bytes before its end;
    a copy longer than the distance repeats what it has just written."""
    if not 0 < distance <= len(out):
        raise ValueError("an LZ4 match outside the output")
    piece = out[-distance:]
    if length > distance:
        piece *= length // distance + 1
    out += piece[:length]


def lz4_block_python(src, size):
    """An LZ4 block without the lz4 module: correct, and far slower."""
    out = bytearray()
    at, end = 0, len(src)

    def extended(value):
        nonlocal at
        if value == 15:
            more = 255
            while more == 255:
                more = src[at]
                at += 1
                value += more
        return value

    while at < end:
        token = src[at]
        at += 1
        literals = extended(token >> 4)
        out += src[at:at + literals]
        at += literals
        if at >= end:
            break
        distance = src[at] | src[at + 1] << 8
        at += 2
        copy_back(out, distance, extended(token & 15) + 4)
        if len(out) > size:
            break
    return bytes(out[:size])


try:
    import lz4.block as _lz4
except ImportError:
    lz4_block = lz4_block_python
else:
    def lz4_block(src, size):
        """An LZ4 block that unpacks to size bytes."""
        return _lz4.decompress(bytes(src), uncompressed_size=size)
