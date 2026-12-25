#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Turns a profile's cave code into lines of its patches (docs/profile.md).

usage: scripts/o2n_cave.py [--check] <.../asm/name.s> [...]

The cave is a piece of read-only memory for code that a profile adds to its
game. Such code is written in asm/<name>.s; this script writes it as `code`
lines into patches/<name>.ini beside that asm folder (in games/<folder>/ or
in games/<folder>/versions/<version>/). --check writes nothing and fails if
a .ini is not what its source gives.

Lines of a source that this script reads itself:

  //! base = 0x<offset>    the code's place in the cave, a multiple of 16
  //! <any other line>     goes into the .ini, before the code. {label} in
                           it becomes cave+0x<offset> of that label
  .include "<name>.inc"    code that several versions share: games/<folder>/asm/
  b main_<hex>             b or bl to an address in the game: the module
                           (main, rtld, sdk, subsdk0 to subsdk9) and the
                           offset in it. Comes out as b:main+0x<hex>

The code is for the Switch 1's processor (ARMv8.0-A). All of it must be in
.text, constants too, and it can have no variables.
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

CAVE_SIZE = 0x4000
LINE_WORDS = 8  # of a `code` line
ARCH = "-march=armv8-a"

BASE_LINE = re.compile(r"base\s*=\s*(0x[0-9a-fA-F]+)")
LABEL_USE = re.compile(r"\{([A-Za-z_.$][A-Za-z0-9_.$]*)\}")
GAME_ADDRESS = re.compile(r"(main|rtld|sdk|subsdk[0-9])_([0-9a-f]+)")

# From the ELF format and its supplement for AArch64.
SHT_SYMTAB, SHT_RELA, SHT_REL = 2, 4, 9
SHF_ALLOC = 2
SHN_UNDEF = 0
STT_SECTION = 3
BRANCHES = {282: "b", 283: "bl"}  # R_AARCH64_JUMP26, R_AARCH64_CALL26
BRANCH_OFFSET = 0x03FFFFFF        # the bits of either that say where to


class Fail(Exception):
    """A source that cannot become a patch file."""


def assembler():
    """The command that assembles for the Switch 1; None if there is none."""
    name = "aarch64-none-elf-as"
    own = os.path.join(os.environ.get("DEVKITPRO", "/opt/devkitpro"), "devkitA64", "bin", name)
    if os.access(own, os.X_OK):
        return [own, ARCH]
    program = shutil.which(name) or shutil.which("aarch64-linux-gnu-as")
    if program:
        return [program, ARCH]
    clang = shutil.which("clang")
    return clang and [clang, "--target=aarch64-none-elf", ARCH, "-c"]


class ObjectFile:
    """What the assembler made: its code, labels and open branches."""

    def __init__(self, data):
        if data[:4] != b"\x7fELF" or data[4:6] != b"\x02\x01":
            raise Fail("what the assembler wrote is no 64-bit ELF file")
        self._data = data
        self._read_sections()
        self._read_symbols()

    def _table(self, layout, section):
        return struct.iter_unpack(layout, self._bytes(section))

    def _bytes(self, section):
        _name, _type, _flags, _addr, at, size, *_ = section
        return self._data[at:at + size]

    def _string(self, section, at):
        return self._bytes(section)[at:].split(b"\0", 1)[0].decode()

    def _read_sections(self):
        layout = struct.Struct("<2I4Q2I2Q")
        first, = struct.unpack_from("<Q", self._data, 0x28)
        count, names = struct.unpack_from("<2H", self._data, 0x3C)
        self._sections = [layout.unpack_from(self._data, first + i * layout.size)
                          for i in range(count)]
        self._names = [self._string(self._sections[names], s[0]) for s in self._sections]
        if ".text" not in self._names:
            raise Fail("the assembler wrote a file without a .text section")
        self._text = self._names.index(".text")
        for i, (name, section) in enumerate(zip(self._names, self._sections)):
            flags, size = section[2], section[5]
            if i != self._text and size and flags & SHF_ALLOC:
                raise Fail("there is something in %s, but only .text gets into the cave: constants "
                           "belong there too, and variables have no place" % name)

    def _read_symbols(self):
        table = next(s for s in self._sections if s[1] == SHT_SYMTAB)
        strings = self._sections[table[6]]
        # (name, kind, section, value)
        self._symbols = [(self._string(strings, name), info & 15, section, value)
                         for name, info, _other, section, value, _size
                         in self._table("<IBBH2Q", table)]

    @property
    def code(self):
        return self._bytes(self._sections[self._text])

    @property
    def labels(self):
        """{label: its offset in the code}"""
        return {name: value for name, kind, section, value in self._symbols
                if name and section == self._text and kind != STT_SECTION}

    def open_ends(self):
        """[(offset, type, symbol, its section, addend)]: the places in the
        code that the assembler left for a linker."""
        found = []
        for section in self._sections:
            kind, size, target = section[1], section[5], section[7]
            if kind == SHT_RELA and target == self._text:
                for at, info, addend in self._table("<2Qq", section):
                    name, _kind, where, _value = self._symbols[info >> 32]
                    found.append((at, info & 0xFFFFFFFF, name, where, addend))
            elif kind in (SHT_RELA, SHT_REL) and size and target != self._text:
                raise Fail("%s has addresses in it that only a linker could fill in, and there is none here"
                           % self._names[target])
        return found


def read_directives(src):
    """(base, [(line number, text)]) of the //! lines of a source."""
    bases, copied = [], []
    for number, line in enumerate(Path(src).read_text(encoding="utf-8").splitlines(), 1):
        mark, text = line.strip()[:3], line.strip()[3:].strip()
        if mark == "//!":
            (bases if BASE_LINE.fullmatch(text) else copied).append((number, text))
    if not bases:
        raise Fail("%s: a line '//! base = 0x<offset>' has to say where in the cave the code goes" % src)
    (number, text), *more = bases
    base = int(BASE_LINE.fullmatch(text).group(1), 16)
    if base % 16 or base >= CAVE_SIZE:
        raise Fail("%s:%d: base must be 16-aligned and inside the cave" % (src, number))
    if more:
        raise Fail("%s:%d: a second base line" % (src, more[0][0]))
    return base, copied


def shared_code(src):
    """The folder of a game's .inc files, for a source of the game or of one of its versions."""
    game = os.path.dirname(os.path.dirname(os.path.abspath(src)))
    if os.path.basename(os.path.dirname(game)) == "versions":
        game = os.path.dirname(os.path.dirname(game))
    return os.path.join(game, "asm")


def assemble(src, command):
    with tempfile.TemporaryDirectory() as work:
        made = os.path.join(work, "cave.o")
        done = subprocess.run([*command, "-I", shared_code(src), "-o", made, src], capture_output=True, text=True)
        if done.returncode:
            raise Fail("%s: the assembler refused it:\n%s" % (src, done.stderr.strip()))
        with open(made, "rb") as f:
            return ObjectFile(f.read())


def code_words(src, made):
    """The code as the words of a .ini: 0x<hex>, or b:main+0x<hex> where it
    branches into the game."""
    values = [value for value, in struct.iter_unpack("<I", made.code)]
    words = ["0x%08x" % value for value in values]
    for at, kind, symbol, section, addend in made.open_ends():
        address = GAME_ADDRESS.fullmatch(symbol)
        if kind not in BRANCHES or section != SHN_UNDEF or addend or not address:
            raise Fail("%s: the instruction at 0x%x needs %s (relocation %d). From here the code can "
                       "only reach the game, with b or bl to a <module>_<hex>" % (src, at, symbol, kind))
        if values[at // 4] & BRANCH_OFFSET:
            raise Fail("%s: text+0x%x: a branch with a filled-in offset" % (src, at))
        module, offset = address.groups()
        words[at // 4] = "%s:%s+0x%x" % (BRANCHES[kind], module, int(offset, 16))
    return words


def fill_labels(src, number, text, base, labels):
    """`text` of line `number` with each {label} as its place in the cave."""
    def place(use):
        label = use.group(1)
        if label not in labels:
            raise Fail("%s:%d: no label %s in the code" % (src, number, label))
        return "cave+0x%x" % (base + labels[label])
    return LABEL_USE.sub(place, text)


def generate(src, asm):
    """The text of the .ini that a source gives."""
    base, copied = read_directives(src)
    made = assemble(src, asm)
    size = len(made.code)
    if not size or size % 4:
        raise Fail("%s: %d bytes of code; it takes one instruction or more, of 4 bytes each" % (src, size))
    if base + size > CAVE_SIZE:
        raise Fail("%s: the code runs past the cave (0x%x bytes at most)" % (src, CAVE_SIZE))
    words = code_words(src, made)
    labels = made.labels

    # This head stands in every patch file made so far: a change here changes them all.
    out = ["# Generated by scripts/o2n_cave.py from asm/%s; edit the source and run"
           % os.path.basename(src),
           "# the script again. %d words at cave+0x%x..0x%x." % (len(words), base, base + size)]
    out.extend(fill_labels(src, number, text, base, labels) for number, text in copied)
    for i in range(0, len(words), LINE_WORDS):
        out.append("code = cave+0x%x %s" % (base + 4 * i, " ".join(words[i:i + LINE_WORDS])))
    return "".join(line + "\n" for line in out)


def target(src):
    """The .ini that belongs to a source."""
    file = Path(src).absolute()
    if file.suffix != ".s" or file.parent.name != "asm":
        raise Fail("%s: this script takes .s files out of an asm folder, a game's or that of one of "
                   "its versions" % src)
    return str(file.parent.with_name("patches") / (file.stem + ".ini"))


def compare(src, out, text):
    try:
        same = Path(out).read_text() == text
    except OSError:
        same = False
    if not same:
        raise Fail("%s is not what %s gives; run scripts/o2n_cave.py %s" % (out, src, src))


def write(_src, out, text):
    os.makedirs(os.path.dirname(out), exist_ok=True)  # the first patch of a version
    Path(out).write_text(text)
    print("o2n_cave: wrote " + out)


def failure(src, command, finish):
    """Does one source; what is wrong with it, or None."""
    try:
        out = target(src)
        finish(src, out, generate(src, command))
    except (Fail, OSError) as e:
        return str(e)
    return None


def main(argv):
    sources = [a for a in argv if a != "--check"]
    if not sources:
        sys.stderr.write(__doc__.splitlines()[2] + "\n")
        return 2
    command = assembler()
    if command is None:
        print("o2n_cave: devkitA64's aarch64-none-elf-as not found (set DEVKITPRO)", file=sys.stderr)
        return 2
    finish = write if len(sources) == len(argv) else compare
    status = 0
    for src in sources:  # all of them, also after one that failed
        why = failure(src, command, finish)
        if why:
            print("o2n_cave: " + why, file=sys.stderr)
            status = 1
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
