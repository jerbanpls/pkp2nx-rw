# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Cross-checks src/common/codec.c against outside references.

SHA-256 against Python's hashlib; LZ4 blocks both ways against the lz4
command-line tool (blocks made by the tool are decoded by codec.c, blocks
made by codec.c are wrapped in an LZ4 frame and decoded by the tool).
The lz4 part is skipped when the tool is not installed.

Run: python3 -I tests/test_codec.py   (prints CODEC_XCHECK_PASS)
"""
import hashlib
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def xxh32(data, seed=0):
    p1, p2, p3, p4, p5 = 2654435761, 2246822519, 3266489917, 668265263, 374761393
    m = 0xFFFFFFFF
    rotl = lambda x, r: ((x << r) | (x >> (32 - r))) & m
    n, i = len(data), 0
    if n >= 16:
        v = [(seed + p1 + p2) & m, (seed + p2) & m, seed & m, (seed - p1) & m]
        while i + 16 <= n:
            for k in range(4):
                w = struct.unpack_from("<I", data, i)[0]
                v[k] = (rotl((v[k] + w * p2) & m, 13) * p1) & m
                i += 4
        h = (rotl(v[0], 1) + rotl(v[1], 7) + rotl(v[2], 12) + rotl(v[3], 18)) & m
    else:
        h = (seed + p5) & m
    h = (h + n) & m
    while i + 4 <= n:
        h = (rotl((h + struct.unpack_from("<I", data, i)[0] * p3) & m, 17) * p4) & m
        i += 4
    while i < n:
        h = (rotl((h + data[i] * p5) & m, 11) * p1) & m
        i += 1
    h ^= h >> 15
    h = (h * p2) & m
    h ^= h >> 13
    h = (h * p3) & m
    return h ^ (h >> 16)


def frame(block, raw_len):
    """One LZ4 frame holding one compressed block (no checksums)."""
    desc = bytes([0x60, 0x40])  # version 1, independent blocks; 64 KiB max
    hc = (xxh32(desc) >> 8) & 0xFF
    out = b"\x04\x22\x4d\x18" + desc + bytes([hc])
    if block:
        out += struct.pack("<I", len(block)) + block
    return out + b"\0\0\0\0"


def blocks_of(fr):
    """The blocks of an LZ4 frame made by the lz4 tool: (data, compressed)."""
    assert fr[:4] == b"\x04\x22\x4d\x18"
    flg = fr[4]
    at = 7 + (8 if flg & 0x08 else 0)
    out = []
    while True:
        size = struct.unpack_from("<I", fr, at)[0]
        at += 4
        if size == 0:
            return out
        out.append((fr[at:at + (size & 0x7FFFFFFF)], not size & 0x80000000))
        at += size & 0x7FFFFFFF
        if flg & 0x10:
            at += 4


def samples(rng):
    yield b""
    yield b"a"
    yield bytes(65536)
    yield bytes(rng.randrange(256) for _ in range(5000))
    text = b"Pokemon of the camp gather near the river at dawn. " * 40
    yield text[:65536]
    for n in (17, 300, 4096, 20000, 65536):
        b = bytearray(n)
        for i in range(0, n, rng.randrange(1, 64)):
            b[i] = rng.randrange(256)
        yield bytes(b)


def main():
    rng = random.Random(7)
    tmp = tempfile.mkdtemp(prefix="codec-")
    try:
        exe = os.path.join(tmp, "tc")
        subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-I" + os.path.join(ROOT, "include"),
                        os.path.join(ROOT, "tests/test_codec.c"),
                        os.path.join(ROOT, "src/common/codec.c"),
                        os.path.join(ROOT, "src/common/util.c"), "-o", exe], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        sys.stderr.write(r.stderr)
        if r.returncode or "CODEC_PASS" not in r.stdout:
            print("self-test failed:", r.stdout.strip())
            return 1

        fails = 0
        inp = os.path.join(tmp, "in")
        # SHA-256 against hashlib: every length 0..300 and some larger ones.
        for n in list(range(301)) + [1000, 4095, 4096, 65537, 1 << 20]:
            data = bytes(rng.randrange(256) for _ in range(n)) if n < 70000 else os.urandom(n)
            open(inp, "wb").write(data)
            got = subprocess.run([exe, "sha", inp], capture_output=True, text=True).stdout.strip()
            if got != hashlib.sha256(data).hexdigest():
                print("sha mismatch at length", n)
                fails += 1

        lz4 = shutil.which("lz4")
        if not lz4:
            print("lz4 tool not found: LZ4 cross-check skipped")
        else:
            blk, out, fr = (os.path.join(tmp, x) for x in ("blk", "out", "fr"))
            for i, data in enumerate(samples(rng)):
                open(inp, "wb").write(data)
                # codec.c's block, decoded by the tool.
                if subprocess.run([exe, "pack", inp, blk]).returncode:
                    print("pack failed on sample", i)
                    fails += 1
                    continue
                open(fr, "wb").write(frame(open(blk, "rb").read(), len(data)))
                r = subprocess.run([lz4, "-d", "-c", fr], capture_output=True)
                if r.returncode or r.stdout != data:
                    print("lz4 tool could not decode codec.c's block, sample", i)
                    fails += 1
                # The tool's block (fast and high compression), decoded by codec.c.
                for level in ("-1", "-9"):
                    r = subprocess.run([lz4, level, "-B4", "-c", inp], capture_output=True, check=True)
                    bl = blocks_of(r.stdout)
                    if not data:
                        continue
                    assert len(bl) == 1, len(bl)
                    b, packed = bl[0]
                    if not packed:
                        continue  # stored as-is: nothing to decode
                    open(blk, "wb").write(b)
                    rc = subprocess.run([exe, "unpack", blk, str(len(data)), out]).returncode
                    if rc or open(out, "rb").read() != data:
                        print("codec.c could not decode the tool's block, sample", i, level)
                        fails += 1
        if fails:
            print("CODEC_XCHECK_FAIL (%d)" % fails)
            return 1
        print("CODEC_XCHECK_PASS")
        return 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
