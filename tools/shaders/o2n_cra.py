# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Reads CRA archives, the single file in which Camelot's Switch 2 games keep
their whole RomFS. o2n_shextract.py looks for shaders in them and
tools/host/o2n_movies.py replaces their movies.

What the format is (nxnative by seedds documented it first):

  Archive   'CRA.', a chunk table that is not needed here, then the files.
  File list not in the archive but in the read-only data of the game's NRO.
            Index finds it through the instructions that use it.
  Record    18 bytes and text: u16 distance back to the record this path
            shares its start with, u8 how many characters it shares, i8 number
            of a common ending (negative: none), u32 size, u40 offset, then
            the rest of the path up to a zero byte. Size and offset are XORed
            with a constant; character c of record i is stored as i - c.
  Scramble  each 16-byte block by itself, with a 32-bit mask that follows from
            the first letters of the file's name (see Cipher).
  Checksum  one word of every plain block added up, both halves XORed.
  Members   a file is often a NARC; a member's first byte says how it is
            packed (undo).
"""
import contextlib
import re
import struct
import zlib
from typing import NamedTuple

from shaderfind import codec

MAGIC = b"CRA."
SKIP_HEADS = (b"FSTM", b"\x1aE\xdf\xa3")  # sound streams, WebM movies

BLOCK = 16
LOW32 = 0xffffffff
LOW64 = 0xffffffffffffffff
NRO_HEAD = struct.Struct("<16x4s16xI")  # its magic and the size of its code


class Error(ValueError):
    """An archive, module or member that does not read as expected."""


# --- the block scramble ------------------------------------------------------

def _xor_table(columns):
    """table[n]: the XOR of the columns whose bit is set in n."""
    table = [0]
    for column in columns:
        table += [column ^ known for known in table]
    return table


class _Crc:
    """The CPU's 64-bit CRC step (crc32x, crc32cx) and the way back for its
    upper half. The step is linear, so four 16-bit lookups make one."""

    def __init__(self, polynomial):
        self.polynomial = polynomial
        columns = [polynomial]  # what bit 63 turns into; each lower bit goes one round more
        while len(columns) < 64:
            last = columns[-1]
            columns.append(last >> 1 ^ (polynomial if last & 1 else 0))
        columns.reverse()
        self.slices = [_xor_table(columns[at:at + 16]) for at in range(0, 64, 16)]
        self._back = None

    def step(self, value):
        a, b, c, d = self.slices
        return a[value & 0xffff] ^ b[value >> 16 & 0xffff] ^ c[value >> 32 & 0xffff] ^ d[value >> 48]

    def _rewind(self, crc):
        """The 32-bit h with step(h << 32) == crc: 32 rounds backwards. Both
        polynomials have their top bit set, which tells the rounds apart."""
        for _ in range(32):
            if crc >> 31:
                crc = (crc ^ self.polynomial) << 1 | 1
            else:
                crc <<= 1
        return crc

    @property
    def back(self):
        """Two 16-bit tables of _rewind."""
        if self._back is None:
            columns = [self._rewind(1 << bit) for bit in range(32)]
            self._back = _xor_table(columns[:16]), _xor_table(columns[16:])
        return self._back


_crcs = {}


def _crc(castagnoli):
    if castagnoli not in _crcs:
        _crcs[castagnoli] = _Crc(0x82f63b78 if castagnoli else 0xedb88320)
    return _crcs[castagnoli]


def _name_mask(path):
    """The mask of a file: a CRC over the game's fixed texts and up to four
    characters of the file's name, which ends at the first '.' or '_'."""
    name = path.rpartition("/")[2]
    start = re.match(r"[^._]{0,4}", name)[0]
    step = _crc(False).step

    def word(text):
        return int.from_bytes(text, "little")

    fixed = step(step(LOW32 ^ word(b"Nintendo")) ^ word(b"/CAMELOT"))
    named = step(int.from_bytes(start.encode("latin1"), "big") ^ word(b"UseUrSk1"))
    return fixed ^ step(named ^ word(b"lls4G00d")) ^ 0x02052636


class Cipher:
    """How one file's blocks are scrambled. The mask's three lowest bits pick
    a variant: 1 swaps the two plain words, 2 takes the second stored word as
    the one the CRC reads, 4 uses CRC-32C in place of CRC-32."""

    def __init__(self, path):
        self.mask = _name_mask(path)
        variant = self.mask & 7
        self.crc = _crc(variant >= 4)
        self.read_word = variant >> 1 & 1
        self.mixed_word = variant & 1      # the plain word made from the one the CRC reads
        self.summed_word = 1 - self.mixed_word
        factor = (self.mask & ~1) ^ (0x11111111 * (variant + 1) | 1)
        self.spread = factor << 32 | 1     # crc * spread: the CRC, and above it crc * factor

    def decode(self, stored):
        """(plain bytes, sum of the summed words) of whole blocks."""
        words = struct.unpack("<%dQ" % (len(stored) // 8), stored)
        a, b, c, d = self.crc.slices
        mask, spread = self.mask, self.spread
        mixed, summed = [], []
        for read, other in zip(words[self.read_word::2], words[1 - self.read_word::2]):
            x = read ^ mask
            wide = (a[x & 0xffff] ^ b[x >> 16 & 0xffff] ^ c[x >> 32 & 0xffff] ^ d[x >> 48]) \
                * spread & LOW64
            mixed.append((wide ^ read << 32) & LOW64 ^ LOW64)
            summed.append(other ^ wide >> 3)
        return self._join(mixed, summed, self.mixed_word), sum(summed) & LOW64

    def encode(self, plain):
        """The stored bytes of whole plain blocks."""
        if len(plain) % BLOCK:
            raise Error("scramble takes whole %d-byte blocks" % BLOCK)
        words = struct.unpack("<%dQ" % (len(plain) // 8), plain)
        low_back, high_back = self.crc.back
        step, mask, spread = self.crc.step, self.mask, self.spread
        read, other = [], []
        for mixed, summed in zip(words[self.mixed_word::2], words[self.summed_word::2]):
            mixed ^= LOW64
            crc = mixed & LOW32
            wide = crc * spread & LOW64
            low = (mixed ^ wide) >> 32
            rest = crc ^ step(low ^ mask)
            read.append((low_back[rest & 0xffff] ^ high_back[rest >> 16]) << 32 | low)
            other.append(summed ^ wide >> 3)
        return self._join(read, other, self.read_word)

    @staticmethod
    def _join(ones, others, place):
        words = [0] * (2 * len(ones))
        words[place::2] = ones
        words[1 - place::2] = others
        return struct.pack("<%dQ" % len(words), *words)


def unscramble(path, raw):
    """(plain bytes, checksum sum) of the whole blocks in raw."""
    return Cipher(path).decode(raw[:len(raw) // BLOCK * BLOCK])


class Entry(NamedTuple):
    """A file of an archive."""
    index: int
    path: str
    size: int
    offset: int
    checksum: int

    def first_block(self, archive):
        """Its first plain block, unchecked: enough to tell what the file is."""
        archive.seek(self.offset)
        return unscramble(self.path, archive.read(BLOCK))[0]

    def data(self, archive):
        """Its plain bytes out of the open archive, checked. The checksum
        includes the padding of the last block."""
        archive.seek(self.offset)
        stored = archive.read(-(-self.size // BLOCK) * BLOCK)
        plain, total = unscramble(self.path, stored)
        if (total >> 32 ^ total) & LOW32 != self.checksum:
            raise Error("%s: the checksum differs" % self.path)
        return plain[:self.size]


# --- the file list in the game's module --------------------------------------


class _Code:
    """The instructions of an NRO, whose addresses are its file offsets."""

    def __init__(self, nro):
        magic, size = NRO_HEAD.unpack_from(nro.ljust(NRO_HEAD.size, b"\0"))
        if magic != b"NRO0" or len(nro) < NRO_HEAD.size:
            raise Error("not an NRO module")
        self.data, self.count = nro, size // 4
        if 4 * self.count > len(nro):
            raise Error("an NRO cut short")

    def at(self, i):
        return struct.unpack_from("<I", self.data, 4 * i)[0] if 0 <= i < self.count else 0

    def matches(self, i, *patterns):
        """True if the instructions from i on fit the (mask, value) pairs."""
        return all(self.at(i + n) & mask == value for n, (mask, value) in enumerate(patterns))

    def with_bytes(self, part, place):
        """The numbers of the instructions that hold part at byte `place`."""
        at = self.data.find(part, place)
        while 0 <= at < 4 * self.count:
            if at % 4 == place:
                yield at // 4
            at = self.data.find(part, at + 1)

    def address(self, i, register=None):
        """What `adrp reg` at i and `add reg, reg` after it make, or None."""
        page, add = self.at(i), self.at(i + 1)
        reg = page & 31
        if page & 0x9f000000 != 0x90000000 or add & 0xffc003ff != 0x91000000 | reg << 5 | reg:
            return None
        if reg == 31 or register not in (None, reg):
            return None
        pages = (page >> 5 & 0x7ffff) << 2 | page >> 29 & 3
        pages -= (pages & 1 << 20) << 1
        return (4 * i & ~0xfff) + (pages << 12) + (add >> 10 & 0xfff)


def _find_records(code):
    """(address, record count): adrp, add, `mov w, #18`, `ldrsh w, [table, w,
    sxtw #1]`, madd, `mov w, #(2 * count)`."""
    for i in code.with_bytes(b"\x02\x80\x52", 1):
        if i >= 2 and code.matches(i, (0xffffffe0, 0x52800240), (0xffe0fc00, 0x78e0d800),
                                   (0xffe08000, 0x1b000000), (0xffe00000, 0x52800000)):
            table = code.address(i - 2, code.at(i + 1) >> 5 & 31)
            if table is not None:
                return table, (code.at(i + 3) >> 5 & 0xffff) // 2
    return None


def _find_checksums(code):
    """The checksums' address is made just before the text 'UseU'."""
    for i in code.with_bytes(b"\x6a\x8e\xd2", 1):
        if code.matches(i, (0xffffffe0, 0xd28e6aa0), (0xffffffe0, 0xf2aaaca0)):
            for before in (1, 2, 3):
                address = code.address(i - before) if i >= before else None
                if address is not None:
                    return address
    return None


def _find_endings(code):
    """The table of common endings, used right after a record's signed byte
    3 is read: `ldrsb`, `tbnz`, `and #0xff`, adrp, add, `ldr x, [x, x, lsl
    #3]`. None when there is none."""
    address = None
    for i in code.with_bytes(b"\xc0\x39", 2):
        if code.matches(i, (0xfffffc00, 0x39c00c00), (0xff000000, 0x37000000),
                        (0xfffffc00, 0x92401c00)) and \
                code.matches(i + 5, (0xffe0fc00, 0xf8607800)):
            address = code.address(i + 3) or address
    return address


class Index:
    """The list of an archive's files, from an NRO file of the game's code."""

    def __init__(self, module):
        with open(module, "rb") as f:
            code = _Code(f.read())
        records, self.checksums = _find_records(code), _find_checksums(code)
        if records is None or self.checksums is None:
            raise Error("%s holds no table of a CRA archive's files" % module)
        self.data = code.data
        self.table, self.count = records
        self.endings = _find_endings(code)
        self._starts = {}  # record number -> its path before the common ending

    def _record(self, i):
        (shift,) = struct.unpack_from("<h", self.data, self.table + 2 * i)
        return self.table + 2 * self.count + 18 * i + shift

    def _text(self, at, number):
        """The text at `at`, stored as differences from number."""
        return bytes(number - c & 0x7f for c in self.data[at:self.data.index(0, at)])

    def _start(self, i):
        """Record i's path without its ending. Those it builds on come first."""
        waiting = []
        while i not in self._starts:
            at = self._record(i)
            back, shared = struct.unpack_from("<HB", self.data, at)
            waiting.append((i, i - back, shared, at))
            if not shared:
                break
            if not 0 < back <= i:
                raise Error("a CRA file table whose paths do not follow each other")
            i -= back
        for i, base, shared, at in reversed(waiting):
            head = self._starts[base][:shared] if shared else b""
            self._starts[i] = head + self._text(at + 13, i)
        return self._starts[i]

    def name(self, i):
        """The path of record i. A '$' stands for the name of the folder."""
        text = self._start(i)
        ending = self.data[self._record(i) + 3]
        if ending < 0x80 and self.endings is not None:
            (at,) = struct.unpack_from("<Q", self.data, self.endings + 8 * ending)
            text += self._text(at, ending)
        first, *rest = text.decode("latin1").split("/")
        path = [first]
        for part in rest:
            path.append(part.replace("$", path[-1]))
        return "/".join(path)

    def _entry(self, i):
        """The Entry of record i; None for one without data, as the first is."""
        size, low, high = struct.unpack_from("<IIB", self.data, self._record(i) + 4)
        if size == 0xff00ff00:
            return None
        (checksum,) = struct.unpack_from("<I", self.data, self.checksums + 4 * i)
        return Entry(i, self.name(i), size ^ 0xff00ff00, (high << 32 | low) ^ 0xff00ff00ff,
                     checksum)

    def files(self):
        """The archive's files, in the order of the table."""
        return [entry for entry in map(self._entry, range(self.count)) if entry]


# --- members -------------------------------------------------------------------

def _narc_sections(narc):
    """{kind: its bytes} of a NARC's sections."""
    if len(narc) < 16 or narc[:4] != b"NARC":
        raise Error("not a NARC")
    at, sections = struct.unpack_from("<HH", narc, 12)
    if at < 16:
        raise Error("NARC sections overlap the header")
    bodies = {}
    for _ in range(sections):
        if at + 8 > len(narc):
            raise Error("a section past the end")
        kind, size = struct.unpack_from("<4sI", narc, at)
        if not 8 <= size <= len(narc) - at:
            raise Error("a NARC section size at %#x is wrong" % at)
        bodies[kind] = narc[at + 8:at + size]
        at += size
    return bodies


def _narc_files(narc):
    """What the BTAF section lists: where each member starts and ends in the
    GMIF section."""
    bodies = _narc_sections(narc)
    if not {b"BTAF", b"GMIF"} <= bodies.keys():
        raise Error("no BTAF or GMIF")
    table, image = bodies[b"BTAF"], bodies[b"GMIF"]
    if len(table) < 4:
        raise Error("NARC BTAF header cut short")
    (count,) = struct.unpack_from("<I", table)
    if count > (len(table) - 4) // 8:
        raise Error("NARC BTAF member table cut short")
    members = []
    for i, (start, end) in enumerate(struct.iter_unpack("<II", table[4:4 + 8 * count])):
        if not start <= end <= len(image):
            raise Error("member %d past the GMIF end" % i)
        members.append(image[start:end])
    return members


def narc_members(narc, name="NARC"):
    """The members of a NARC. An error begins with its name."""
    try:
        return _narc_files(narc)
    except Error as why:
        raise Error("%s: %s" % (name, why)) from None


def _undo_lz(d, at, out):
    """Appends to out what the LZ data from d[at] on stands for. An IndexError
    says that the data is cut short."""
    while at < len(d):
        control = -d[at] & 0xff
        at += 1
        left, copies = 8, control  # items to come, and which of them are copies
        while left:
            plain = left - copies.bit_length()
            if plain:
                out += d[at:at + plain]
                at += plain
                left -= plain
                continue
            left -= 1
            copies ^= 1 << left
            length, distance = d[at] & 15, d[at] >> 4 | d[at + 1] << 4
            at += 2
            if not distance:
                return
            if length == 0:
                length = 0x10 + d[at]
                at += 1
            elif length == 1:
                length = 0x110 + (d[at] | d[at + 1] << 8)
                at += 2
            if distance > len(out):
                raise Error("an LZ copy that starts before the output does")
            codec.copy_back(out, distance, length)
        if at > len(d) and control:  # only a group of all plain bytes may end early
            raise IndexError


def _unpack_lz(d, start):
    """Camelot's own LZ. A control byte, stored negated, describes eight items
    from its highest bit down: 0 a plain byte, 1 a copy. A copy is a word of
    12 bits distance and 4 bits length; length 0 and 1 have one and two bytes
    more. Distance 0 ends the data."""
    out = bytearray()
    try:
        _undo_lz(d, start, out)
    except IndexError:
        raise Error("an LZ member cut short") from None
    return bytes(out)


def _chunks(d):
    """'MMMM', u32 total, u32 count, u32 length of each chunk; the chunks
    follow, 16-byte aligned, each packed for itself."""
    (count,) = struct.unpack_from("<I", d, 8)
    at = 12 + 4 * count
    for length in struct.unpack_from("<%dI" % count, d, 12):
        at = -(-at // 16) * 16
        yield d[at:at + length]
        at += length


def _inflated(d, bits):
    """What zlib makes of d, or None when it is no such data."""
    with contextlib.suppress(zlib.error):
        return zlib.decompress(d, bits)
    return None


def undo(d, zstd_decompress):
    """A member's data unpacked. Its first byte names the packing; data that
    is not packed comes back as it is. zstd_decompress gives None when there
    is no zstd module."""
    kind, size = d[0] if d else None, len(d)
    if d[:4] == b"MMMM":
        return b"".join(undo(chunk, zstd_decompress) for chunk in _chunks(d))
    if d[:4] == b"Z\0\0\0":
        plain = zstd_decompress(d[8:])
        if plain is not None:
            return plain
        raise Error("packed with zstd, for which this Python has no module")
    if kind == 0x94 and size >= 8:
        return codec.lz4_block(d[8:], struct.unpack_from("<I", d, 4)[0])
    if kind == 0x50 and size >= 8:
        return _unpack_lz(d, 8)
    if kind == 0x60 and size >= 4:
        return _unpack_lz(d, 4)
    if size >= 16:
        if kind in (0x70, 0x80):
            return d[16:]
        if kind in (0x00, 0x10, 0x20, 0x30):
            plain = _inflated(d[16:], -15 if kind == 0x30 else 47)
            if plain is not None:  # else plain data that happens to start with such a byte
                return plain
    return d
