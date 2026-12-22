# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""What an NVN2 shader is (control section, code area, stage, key) and the
collector every reader hands its shaders to.

A control section starts with a magic and the version 0xc9; it holds its own
length at +0x30, the code area's at +0x44 and, for the stages that are not
graphics, the stage at +0x56."""
import collections
import hashlib
import struct

VERSION = 0xc9
MAGIC = b"\x34\x12\x76\x98" + struct.pack("<I", VERSION)
HEADER = 0x48                        # the bytes of a control section in the key
OWN_LENGTH, CODE_LENGTH, KIND = 0x30, 0x44, 0x56

GRAPHICS = ("vs", "hs", "ds", "gs", "ps")
STAGES = GRAPHICS + ("cs",)          # the ones translated, in a BNSH program's order
_KINDS = {5: "cs", 6: "ts", 7: "ms", 8: "rt"}
_SPH_TYPES = dict(enumerate(GRAPHICS, 1))


def u32(data, at):
    return struct.unpack_from("<I", data, at)[0]


def is_control(control):
    return len(control) >= HEADER and control[:len(MAGIC)] == MAGIC


def matches(control, code):
    """A control section whose stated code length is that of code."""
    return is_control(control) and u32(control, CODE_LENGTH) == len(code)


def stage(control, code):
    """vs..cs, ts, ms, rt or None. The control section names the stages that
    are not graphics; for the others it is the shader type in bits 10..13 of
    the first word of the program header. Older GLSLC leaves that type zero in
    a vertex shader, whose header type (bits 0..4) is then 1."""
    if len(control) > KIND and control[KIND] in _KINDS:
        return _KINDS[control[KIND]]
    if len(code) < 4:
        return None
    word = u32(code, 0)
    kind = word >> 10 & 15
    if not kind and word & 31 == 1:
        return "vs"
    return _SPH_TYPES.get(kind)


def key(control, code):
    """The runtime's name for a shader (src/runtime/nvn.c, shader_key): the
    control section's header with its own length as zeros, then the code."""
    digest = hashlib.sha256(bytes(control[:OWN_LENGTH]))
    digest.update(bytes(4))
    digest.update(bytes(control[OWN_LENGTH + 4:HEADER]))
    digest.update(bytes(code))
    return digest.hexdigest()[:16]


class Collector:
    """The shaders of one job, each written once to its part file as it is
    found, the graphics programs they form and the counts of what was not
    taken."""

    def __init__(self, part_path):
        self.part_path = part_path
        self._part = None
        self.index = {}                    # key -> (stage, offset, control length, code length, where)
        self.programs = set()              # (vs, hs, ds, gs, ps) keys, "-" for none
        self.skipped = collections.Counter()

    def close(self):
        if self._part:
            self._part.close()

    def add(self, where, control, code):
        """Takes one shader; (stage, key) if it is one to translate."""
        if not is_control(control):
            why = "GLSLC output or BNSH stage not in the NVN2 format"
        elif not matches(control, code):
            why = "NVN2 control section and code area disagree"
        else:
            kind = stage(control, code)
            if kind in STAGES:
                return kind, self._store(kind, where, control, code)
            why = "stage %s (no translation)" % (kind or "unknown")
        self.skipped[why] += 1
        return None

    def _store(self, kind, where, control, code):
        name = key(control, code)
        if name not in self.index:
            if self._part is None:
                self._part = open(self.part_path, "wb")
            self.index[name] = (kind, self._part.tell(), len(control), len(code), where)
            self._part.write(control)
            self._part.write(code)
        return name

    def program(self, taken):
        """One program of a container, from what add() returned for its
        shaders. Compute shaders and lone stages make none."""
        found = dict(t for t in taken if t and t[0] != "cs")
        if len(found) > 1:
            self.programs.add(tuple(found.get(s, "-") for s in GRAPHICS))
