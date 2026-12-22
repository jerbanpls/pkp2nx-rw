# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The two containers the shader compiler and Nintendo's tools write: GLSLC
outputs and BNSH files.

The knowledge of both formats comes from nxnative's shader extractor (MIT,
Copyright (c) 2026 seedds, see ../LICENSE-nxnative.txt).

GLSLC output: magic; +0x30 version of the GPU code (+0x44 zero); +0x5c total
length; +0x64 section count; section headers of 0x98 bytes from +0xa8: u32
length, u32 data offset, u32 type (0: GPU code) and at +0x30 four u32 (control
offset, code offset, code length, control length) within the section.

BNSH: +0x60 'grsc'; +0x7c variation count; +0x80 pointer to the variations
(0x40 bytes each, program pointer at +0x10); a program has one stage pointer
per stage from +0x08; a stage has at +0x08 the control and code pointers and
then the code and control lengths. Pointers count from the file's start."""
import re
import struct

from shaderfind.nvn2 import STAGES, VERSION, matches, u32

GLSLC_MAGIC = b"\x91\x68\x86\x19"
BNSH_MAGIC = b"BNSH" + bytes(4)

SECTION_TABLE, SECTION_SIZE = 0xa8, 0x98


def _glslc_code(data, start):
    """[(control, code)] of the GLSLC output at start; None when it is not for
    this GPU or its headers do not fit (the magic alone is only 4 bytes)."""
    if start + 0x68 > len(data):
        return None
    if u32(data, start + 0x30) != VERSION or u32(data, start + 0x44):
        return None
    total, count = u32(data, start + 0x5c), u32(data, start + 0x64)
    headers = start + SECTION_TABLE
    if not (0 < total <= len(data) - start and 0 < count <= 16
            and headers + SECTION_SIZE * count <= len(data)):
        return None
    pairs = []
    for header in range(headers, headers + SECTION_SIZE * count, SECTION_SIZE):
        length, offset, kind = struct.unpack_from("<3I", data, header)
        if kind:
            continue
        control_at, code_at, code_size, control_size = struct.unpack_from("<4I", data, header + 0x30)
        if (offset + length > total or control_at + control_size > length
                or code_at + code_size > length):
            return None
        body = start + offset
        pairs.append((data[body + control_at:body + control_at + control_size],
                      data[body + code_at:body + code_at + code_size]))
    return pairs


def glslc(data, label, out):
    """Every GLSLC output anywhere in data. The stages of one output are one
    program."""
    for hit in re.finditer(re.escape(GLSLC_MAGIC), data):
        pairs = _glslc_code(data, hit.start())
        if pairs is None:
            continue
        where = "%s#GLSLC@%#x" % (label, hit.start())
        out.program([out.add(where, control, code) for control, code in pairs
                     if matches(control, code)])


def bnsh(data, base, label, out):
    """The BNSH file that starts at base."""
    def pointer(at):
        return struct.unpack_from("<Q", data, at)[0] if 0 <= at <= len(data) - 8 else None

    if base + 0x88 > len(data) or data[base + 0x60:base + 0x64] != b"grsc":
        out.skipped["BNSH magic without a grsc block"] += 1
        return
    variations = u32(data, base + 0x7c)
    table = pointer(base + 0x80)
    if variations > 1 << 20:
        out.skipped["BNSH with a damaged variation table"] += 1
        return
    for number in range(variations):
        program = pointer(base + table + 0x40 * number + 0x10)
        if not program:
            continue
        where = "%s#BNSH@%#x#var%d" % (label, base, number)
        taken = []
        for slot in range(len(STAGES)):
            record = pointer(base + program + 8 + 8 * slot)
            if not record or base + record + 0x20 > len(data):
                continue
            control_at, code_at, code_size, control_size = \
                struct.unpack_from("<QQII", data, base + record + 8)
            control_at += base
            code_at += base
            if control_at + control_size > len(data) or code_at + code_size > len(data):
                out.skipped["BNSH stage outside the file"] += 1
                continue
            taken.append(out.add(where, data[control_at:control_at + control_size],
                                 data[code_at:code_at + code_size]))
        out.program(taken)
