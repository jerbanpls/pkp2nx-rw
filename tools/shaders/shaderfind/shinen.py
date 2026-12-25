# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Shin'en's .shdr files (magic SHN!).

The header names three blocks, each stored plain or as one LZ4 block: data
(control sections and the records naming them), a pointer table and the GPU
code. The pointer table is u32 group count, then per group s32 target block
(-1 data, 1 code), u32 count and the offsets of the data block's words that
point into it. A record is a code pointer followed by a control section
pointer."""
import struct

from shaderfind.codec import lz4_block
from shaderfind.nvn2 import CODE_LENGTH, HEADER, OWN_LENGTH, is_control, u32

MAGIC = b"SHN!"
TO_DATA, TO_CODE = -1, 1


def _blocks(data):
    if len(data) < 0x38:
        raise ValueError("the header is cut short")
    words = struct.unpack_from("<13I", data, 4)
    blocks = []
    # Each block's header fields start with offset, stored length and length.
    for first in (0, 5, 8):
        at, stored, length = words[first:first + 3]
        if at + stored > len(data):
            raise ValueError("a block lies outside the file")
        raw = data[at:at + stored]
        block = bytes(raw) if stored == length else lz4_block(raw, length)
        if len(block) != length:
            raise ValueError("a block unpacks to another size")
        blocks.append(block)
    return blocks


def _pointers(table):
    """{target block: the offsets of the words pointing into it}."""
    by_target, at = {}, 4
    for _ in range(u32(table, 0)):
        target, count = struct.unpack_from("<iI", table, at)
        by_target.setdefault(target, set()).update(struct.unpack_from("<%dI" % count, table, at + 8))
        at += 8 + 4 * count
    return by_target


def shdr(data, label, out):
    try:
        records, table, code = _blocks(data)
        pointers = _pointers(table)
    except Exception as e:  # our own checks, the LZ4 decoders, a cut table
        out.skipped["SHN! file not read: %s" % str(e).split(": ", 1)[-1]] += 1
        return
    to_data = pointers.get(TO_DATA, ())
    for at in sorted(pointers.get(TO_CODE, ())):
        if at + 8 not in to_data or at + 16 > len(records):
            continue
        code_at, control_at = struct.unpack_from("<QQ", records, at)
        if not is_control(records[control_at:control_at + HEADER]):
            continue
        control_size = u32(records, control_at + OWN_LENGTH)
        code_size = u32(records, control_at + CODE_LENGTH)
        if control_at + control_size > len(records) or code_at + code_size > len(code):
            out.skipped["SHN! shader outside its block"] += 1
            continue
        out.add("%s#SHN@%#x" % (label, control_at), records[control_at:control_at + control_size],
                code[code_at:code_at + code_size])
