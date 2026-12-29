# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The small form of a shader pack (include/o2n/nvn_pack.h, O2N_PACK_MAGIC_SMALL):
how one shader is packed and unpacked. o2n_shpack.py writes the files, and
src/common/smallpack.c is the console's side."""
import collections
import hashlib
import os
import struct
import threading
from concurrent.futures import ThreadPoolExecutor

try:
    from compression import zstd  # Python 3.14
except ImportError:
    try:
        from backports import zstd
    except ImportError:
        zstd = None

MAGIC = b"PKPSHPK2"
SHARED_PLACE = struct.Struct("<II")     # offset, size
GROUP = 32          # O2N_PACK_CODE_GROUP: a scheduling word and three instructions
SHADER_MOST = 16 << 20  # O2N_PACK_SHADER_MAX
SHARED_MOST = 1 << 20
SHARED_PART = 64    # a pack this many times the shared words' size gets that many of them
# Of the levels, the one with the best size for its time: 19 takes twice as long for 1 % less.
LEVEL = 17


def code_place(shader):
    """Where the code of a pack's shader begins."""
    _stage, cb, tx, im, sb, _flags, bank2 = struct.unpack_from("<7B", shader)
    module = 8 + 2 * (cb + tx + im + sb) + 6 * bank2
    module += -module % 8
    return module + struct.unpack_from("<I", shader, module + 8)[0]


def packed_order(shader):
    """The shader with its code in the order that packs best: scheduling words,
    the instructions' registers (2 bytes each), the rest of the instructions."""
    code = code_place(shader)
    groups = max(0, len(shader) - code) // GROUP
    if not groups:
        return bytes(shader)
    end = code + groups * GROUP
    halves = memoryview(shader)[code:end].cast("B").cast("H")
    out = memoryview(bytearray(end - code)).cast("H")
    schedule, registers, rest = out[:4 * groups], out[4 * groups:7 * groups], out[7 * groups:]
    for k in range(4):
        schedule[k::4] = halves[k::16]
    for i in range(3):
        registers[i::3] = halves[4 * i + 4::16]
        for k in range(3):
            rest[3 * i + k::9] = halves[4 * i + 5 + k::16]
    return b"".join((shader[:code], out, shader[end:]))


def gpu_order(packed):
    """packed_order undone."""
    code = code_place(packed)
    groups = max(0, len(packed) - code) // GROUP
    if not groups:
        return bytes(packed)
    end = code + groups * GROUP
    halves = memoryview(packed)[code:end].cast("B").cast("H")
    schedule, registers, rest = halves[:4 * groups], halves[4 * groups:7 * groups], halves[7 * groups:]
    out = memoryview(bytearray(end - code)).cast("H")
    for k in range(4):
        out[k::16] = schedule[k::4]
    for i in range(3):
        out[4 * i + 4::16] = registers[i::3]
        for k in range(3):
            out[4 * i + 5 + k::16] = rest[3 * i + k::9]
    return b"".join((packed[:code], out, packed[end:]))


def choose_shared(sizes, read):
    """The shared words for shaders of these sizes: whole ones from all over the
    pack until the room is full. read(n) is the n-th. Keys are hashes, so even
    steps through the sorted pack take them by chance, but always the same."""
    total = sum(sizes)
    room = min(SHARED_MOST, total // SHARED_PART)
    if not room:
        return b""
    fitting = max(1, len(sizes) * room // total)
    step = max(1, len(sizes) // (2 * fitting))  # twice as many, for those too large
    chosen = []
    for n in range(0, len(sizes), step):
        if sizes[n] <= room:
            chosen.append(packed_order(read(n)))
            room -= sizes[n]
    return b"".join(chosen)


class Coder:
    """Packs and unpacks the shaders of one file, from any thread."""

    def __init__(self, shared=b""):
        self.shared = bytes(shared)
        self.words = zstd.ZstdDict(self.shared, is_raw=True) if self.shared else None
        self.own = threading.local()

    def pack(self, shader):
        if not hasattr(self.own, "packer"):
            parameter = zstd.CompressionParameter
            self.own.packer = zstd.ZstdCompressor(
                options={parameter.compression_level: LEVEL, parameter.checksum_flag: 1},
                zstd_dict=self.words and self.words.as_digested_dict)
        return self.own.packer.compress(packed_order(shader), zstd.ZstdCompressor.FLUSH_FRAME)

    def unpack(self, frame):
        """ValueError for damaged ones."""
        try:
            return gpu_order(zstd.decompress(frame, zstd_dict=self.words))
        except (zstd.ZstdError, struct.error, IndexError, TypeError) as why:
            raise ValueError("a damaged shader (%s)" % why) from None

    def start(self, frame, length):
        """At least the first `length` bytes, right up to where the code begins."""
        try:
            return zstd.ZstdDecompressor(zstd_dict=self.words).decompress(frame, max_length=length)
        except zstd.ZstdError as why:
            raise ValueError("a damaged shader (%s)" % why) from None


def in_threads(work, items):
    """work(item) of each, in order, with few of them waiting at a time. zstd
    lets other threads run while it packs."""
    threads = max(1, (os.cpu_count() or 2) - 1)
    waiting = collections.deque()
    with ThreadPoolExecutor(threads) as pool:
        for item in items:
            waiting.append(pool.submit(work, item))
            if len(waiting) > 4 * threads:
                yield waiting.popleft().result()
        while waiting:
            yield waiting.popleft().result()


def same_bytes(shader):
    """What two shaders have in common only if they are the same."""
    return hashlib.sha256(shader).digest()
