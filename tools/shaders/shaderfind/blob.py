# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""What is done with a run of plain bytes, whichever container it came out
of."""
from shaderfind import agl
from shaderfind.compiled import BNSH_MAGIC, GLSLC_MAGIC, bnsh, glslc

_AGL = {b"BAHS": agl.bahs, b"NDSR": agl.ndsr}


def scan(data, label, out):
    """agl's and sead's containers, as the data itself or (agl's) as members
    of a SARC archive; else GLSLC outputs and BNSH files anywhere in it."""
    head = data[:4]
    if head in _AGL:
        _AGL[head](data, label, out)
        return
    if head == b"SARC":
        for name, member in agl.sarc_members(data):
            reader = _AGL.get(member[:4])
            if reader:
                reader(member, "%s/%s" % (label, name), out)
    elif agl.sead(data, label, out):
        return
    # find(), never "in": "in" on an mmap looks for single bytes only.
    if data.find(GLSLC_MAGIC) >= 0:
        glslc(data, label, out)
    at = data.find(BNSH_MAGIC)
    while at >= 0:
        bnsh(data, at, label, out)
        at = data.find(BNSH_MAGIC, at + len(BNSH_MAGIC))
