# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The containers of Nintendo's engine libraries: SARC archives, agl's shader
archives (BAHS) and its NDSR upscaler pack, sead's primitive drawer.

The BAHS, NDSR and sead layouts come from nxnative's shader extractor (MIT,
Copyright (c) 2026 seedds, see ../LICENSE-nxnative.txt)."""
import bisect
import collections
import struct

from shaderfind.nvn2 import CODE_LENGTH, HEADER, OWN_LENGTH, is_control, stage, u32


def sarc_members(data):
    """[(name, bytes)] of a SARC archive, [] when any part of it does not fit.
    Header: +4 its length, +6 byte order mark, +0xc data start. SFAT: +6 entry
    count, then 16 bytes each (hash, name attribute, start, end). SFNT: the
    names."""
    if len(data) < 0x14 or data[:4] != b"SARC":
        return []
    endian = {b"\xff\xfe": "<", b"\xfe\xff": ">"}.get(bytes(data[6:8]))
    if not endian:
        return []
    header, _, _, body = struct.unpack_from(endian + "HHII", data, 4)
    if header + 12 > len(data):
        return []
    count = struct.unpack_from(endian + "H", data, header + 6)[0]
    entries = header + 12
    names = entries + 16 * count + 8
    if not names <= body <= len(data):
        return []
    members = []
    for number in range(count):
        _, attribute, start, end = struct.unpack_from(endian + "4I", data, entries + 16 * number)
        if not start <= end <= len(data) - body:
            return []
        name = "#%d" % number
        if attribute >> 24:
            at = names + 4 * (attribute & 0xffffff)
            stop = data.find(b"\0", at)
            name = bytes(data[at:stop if stop >= 0 else len(data)]).decode("utf-8", "replace")
        members.append((name, data[body + start:body + end]))
    return members


# --- agl shader archives -------------------------------------------------------

def _entries(data, region, region_size):
    """{entry offset: (control offset, control, code)} of every place in the
    table area that reads as a binary's 16-byte entry: u32 code offset in the
    code region (0x100 aligned), u32 0, u32 control length, s32 control offset
    from the entry. Control sections are shared between programs, so a shader
    is found through its entry only."""
    found = {}
    for at in range(0, region - 16, 4):
        code_at, zero, control_size, relative = struct.unpack_from("<IIIi", data, at)
        start = at + relative
        if (zero or code_at % 0x100 or not HEADER <= control_size < 0x10000
                or start < 0 or start + control_size > region):
            continue
        control = data[start:start + control_size]
        if not is_control(control):
            continue
        size = u32(control, CODE_LENGTH)
        if code_at + size > region_size:
            continue
        code = data[region + code_at:region + code_at + size]
        if stage(control, code) is not None:
            found[at] = (start, control, code)
    return found


def _outside_headers(found):
    """The entries that do not lie in some control section's header: those
    bytes can read as an entry too."""
    starts = sorted(start for start, _, _ in found.values())

    def inside(at):
        before = bisect.bisect_right(starts, at)
        return before > 0 and at < starts[before - 1] + HEADER

    return {at for at in found if not inside(at)}


def _binary_array(data, region, entries):
    """([(entry offset, kind)], end) of the array that holds the entries, or
    None. It ends before the first entry's record: u32 length, u32 count, then
    per binary u32 record length, u32 kind (0 vertex, 1 fragment, 3 compute),
    two u32 and the entry. About one entry in a hundred may be a false match
    that has no record."""
    if not entries:
        return None
    array = min(entries) - 0x18
    if array < 0x20:
        return None
    length, count = struct.unpack_from("<II", data, array)
    end = array + length
    allowed = max(1, len(entries) // 100)
    if not count or end > region or count < len(entries) - allowed:
        return None
    records, at = [], array + 8
    for _ in range(count):
        if at + 0x20 > end:
            return None
        size, kind = struct.unpack_from("<II", data, at)
        if size < 0x20:
            return None
        records.append((at + 0x10, kind))
        at += size
    if at != end or len(entries - {entry for entry, _ in records}) > allowed:
        return None
    return records, end


def _program_ranges(data, start, binaries):
    """[(first, end)] binaries of each program, from the array after the
    binaries (u32 length, u32 count, then per program u32 record length, u32
    name length, u32 stage mask, u32 first binary); [] when it does not read
    back."""
    if start + 8 > len(data):
        return []
    length, count = struct.unpack_from("<II", data, start)
    end = start + length
    if end > len(data) or not count:
        return []
    firsts, at = [], start + 8
    for _ in range(count):
        if at + 16 > end:
            return []
        size, _, _, first = struct.unpack_from("<4I", data, at)
        if size < 16 or first > binaries or (firsts and first < firsts[-1]):
            return []
        firsts.append(first)
        at += size
    if at != end:
        return []
    return list(zip(firsts, firsts[1:] + [binaries]))


def bahs(data, label, out):
    """A .sharcb archive: +0x18 length of the code region, +0x1c its start.
    A program's n-th vertex and n-th fragment binary make one program."""
    if len(data) < 0x20:
        return
    region_size, region = struct.unpack_from("<II", data, 0x18)
    if region < 0x20 or region + region_size > len(data):
        out.skipped["agl shader archive with its code region outside the file"] += 1
        return
    found = _entries(data, region, region_size)
    entries = _outside_headers(found)
    array = _binary_array(data, region, entries)
    records, ranges = [], []
    if array:
        records, end = array
        entries &= {entry for entry, _ in records}
        ranges = _program_ranges(data, end, len(records))
    taken = {at: out.add("%s#BAHS@%#x" % (label, at), *found[at][1:]) for at in sorted(entries)}
    for first, last in ranges:
        variants = collections.defaultdict(list)
        seen = [0, 0]
        for entry, kind in records[first:last]:
            if kind in (0, 1):
                if taken.get(entry):
                    variants[seen[kind]].append(taken[entry])
                seen[kind] += 1
        for stages in variants.values():
            out.program(stages)


# --- NDSR and sead -------------------------------------------------------------

def _control_at(data, at):
    return at + HEADER <= len(data) and is_control(data[at:at + HEADER])


def ndsr(data, label, out):
    """agl_ndsr.pck: 'NDSR', then records up to a zero one, starting at +0x10
    or +0x14 (wherever they point at control sections). A shader's record is
    16 bytes: u32 control offset, u32 control length << 4 | type, u32 code
    offset, u32 code length / 16 << 8 | type; the other records are 8 bytes of
    constants. A pixel shader's record follows its vertex shader's."""
    if len(data) < 0x20 or data[:4] != b"NDSR":
        return

    def pointing(start):
        return sum(_control_at(data, u32(data, start + 16 * i))
                   for i in range(min(16, (len(data) - start) // 16)))

    at = max((0x10, 0x14), key=pointing)
    vertex = None
    while at + 16 <= len(data):
        control_at, packed, code_at, last = struct.unpack_from("<4I", data, at)
        if not (control_at or packed or code_at or last):
            return
        if not _control_at(data, control_at):
            at += 8
            continue
        at += 16
        control = data[control_at:control_at + max(packed >> 4, HEADER)]
        size = u32(control, CODE_LENGTH)
        code = data[code_at:code_at + size]
        kind = stage(control, code) if len(code) == size else None
        if kind is None:
            out.skipped["NDSR record with a code area outside the pack"] += 1
            continue
        taken = out.add("%s#NDSR@%#x" % (label, control_at), control, code)
        if kind == "vs":
            vertex = taken
        elif kind == "ps" and vertex:
            out.program([vertex, taken])
            vertex = None


def sead(data, label, out):
    """primitive_drawer_nvn2_shader.bin: four u32 offsets (vertex and pixel
    control section, vertex and pixel code). Takes both shaders and returns
    True only when the whole file reads that way."""
    if len(data) < 0x10:
        return False
    offsets = struct.unpack_from("<4I", data)
    shaders = []
    for kind, control_at, code_at in zip(("vs", "ps"), offsets[:2], offsets[2:]):
        if control_at < 0x10 or not _control_at(data, control_at):
            return False
        length = max(u32(data, control_at + OWN_LENGTH), HEADER)
        control = data[control_at:control_at + length]
        size = u32(control, CODE_LENGTH)
        code = data[code_at:code_at + size]
        if len(code) != size or stage(control, code) != kind:
            return False
        shaders.append(("%s#SEADPRIM@%#x" % (label, control_at), control, code))
    out.program([out.add(*shader) for shader in shaders])
    return True
