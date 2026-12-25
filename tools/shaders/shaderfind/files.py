# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Which reader a file of the dump goes to, and the jobs a run is made of. A
job is (path, label, portion, size); portion is None for a whole file, else
what part of an archive it covers."""
import hashlib
import os
import struct
import sys

import o2n_cra
from shaderfind import blob, camelot, capcom, koei, shinen, unreal
from shaderfind.codec import lz4_block, zstd_decompress
from shaderfind.nvn2 import Collector, u32

ZSTD_MAGIC = b"\x28\xb5\x2f\xfd"


def nso_image(path):
    """The memory image of an NSO: its three segments (header: file offset,
    memory offset, length from +0x10; stored lengths from +0x60), each
    LZ4 compressed and checked against its SHA-256 (+0xa0) as the flags at
    +0x0c say."""
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 0x100 or data[:4] != b"NSO0":
        raise ValueError("%s is not an NSO file. The dump needs the game's own main." % path)

    def broken(what, *values):
        return ValueError("%s is %s. Copy the dump again." % (path, what % values))

    flags = u32(data, 0x0c)
    segments = []
    for number, name in enumerate(("text", "rodata", "data")):
        at, address, length = struct.unpack_from("<III", data, 0x10 + 0x10 * number)
        segments.append((name, at, address, length, u32(data, 0x60 + 4 * number)))
    needed = max(at + stored for _, at, _, _, stored in segments)
    if len(data) < needed:
        raise broken("cut short: %d of %d bytes", len(data), needed)
    loaded = []
    for number, (name, at, address, length, stored) in enumerate(segments):
        raw = data[at:at + stored]
        if flags & 1 << number:
            try:
                plain = lz4_block(raw, length)
            except Exception as e:
                raise broken("damaged: its %s does not decompress (%s)", name, e) from None
        else:
            plain = raw[:length]
        digest = data[0xa0 + 0x20 * number:0xc0 + 0x20 * number]
        if flags & 8 << number and hashlib.sha256(plain).digest() != digest:
            raise broken("damaged: its %s does not match the hash in its header", name)
        loaded.append((address, plain))
    image = bytearray(max(address + len(plain) for address, plain in loaded))
    for address, plain in loaded:
        image[address:address + len(plain)] = plain
    return bytes(image)


def _archive(data, head, label, out):
    """A KPKA or Unreal archive read through its file table. False for any
    other file, and for one whose table cannot be read (the summary says
    why): that is then read as plain data."""
    engine_pak = head[:4] != capcom.MAGIC
    try:
        if not engine_pak:
            found = capcom.entries(data)
        else:
            footer = unreal.footer_at(data)
            if footer < 0:
                return False
            found = tuple(unreal.archives(data, footer))
    except ValueError as e:
        out.skipped["%s: read as plain data" % e] += 1
        return False
    reader = unreal if engine_pak else capcom
    reader.scan(data, label, out, found)
    return True


def _whole(path, label, out):
    if label == "main":
        blob.scan(nso_image(path), "main", out)
        return
    with open(path, "rb") as f:
        if label.startswith("nro:"):
            blob.scan(f.read(), label, out)
            return
        head = f.read(16)
    if head[:8] in (koei.IDRK, koei.PDRK):
        koei.rdb(path, label, out)
    elif head[:4] == shinen.MAGIC:
        with open(path, "rb") as f:
            shinen.shdr(f.read(), label, out)
    elif koei.index_of(path):
        koei.linkdata(path, label, out)
    elif os.path.getsize(path):
        with open(path, "rb") as f, koei.mapped(f) as data:
            if _archive(data, head, label, out):
                return
            if head[:4] == ZSTD_MAGIC:
                plain = zstd_decompress(data)
                if plain is None:
                    out.skipped["zstd file (no zstd module)"] += 1
                else:
                    blob.scan(plain, label, out)
            else:
                plain = koei.unchunk(data)
                blob.scan(data if plain is None else plain, label, out)


def _portion(path, label, portion, out):
    if portion is None:
        _whole(path, label, out)
        return
    name = label.split("[", 1)[0]
    if portion[0] == "cra":
        camelot.files(path, name, portion[1], out)
        return
    with open(path, "rb") as f, koei.mapped(f) as data:
        if portion[0] == "kpka":
            capcom.scan(data, name, out, portion[1])
        else:
            unreal.scan(data, name, out, portion[1], portion[2])


def run_job(job):
    """One job, in a worker process: (number, path, label, portion, out dir)
    -> (label, part file, shaders, skipped, programs)."""
    number, path, label, portion, folder = job
    part = "%d.bin" % number
    out = Collector(os.path.join(folder, "parts", part))
    try:
        _portion(path, label, portion, out)
    except Exception as e:
        # The error travels back pickled, and not all can be (lz4's own names
        # a module that does not import): send its text.
        raise RuntimeError("%s: %s: %s" % (label, type(e).__name__, e)) from None
    finally:
        out.close()
    return label, part, out.index, out.skipped, out.programs


def plan(main_nso, modules, romfs, workers, skipped):
    """The jobs of a run: main first, then the modules and RomFS files from
    the largest down, so that no long one runs alone at the end."""
    paths = sorted((os.path.join(folder, name), "/" + os.path.relpath(os.path.join(folder, name), romfs))
                   for folder, _, names in os.walk(romfs) for name in names)
    indexes = {koei.index_of(path) for path, _ in paths}   # read with their archive
    jobs = [(path, "nro:" + os.path.basename(path), None, os.path.getsize(path))
            for path in modules]
    parts = max(workers, 8)
    for path, label in paths:
        if path in indexes:
            continue
        with open(path, "rb") as f:
            head = f.read(4)
        if head == o2n_cra.MAGIC:
            split = camelot.jobs(path, label, modules)
            if split is None:
                skipped["CRA archive (no module with its file table)"] += 1
                print("o2n_shextract: %s: its list of files is in a module that the game loads, and "
                      "none of the modules here has it. Get them from the console "
                      "with scripts/sdftp.py pull-modules <profile>" % label, file=sys.stderr)
            else:
                jobs += split
            continue
        split = capcom.jobs(path, label, parts) if head == capcom.MAGIC else None
        size = os.path.getsize(path)
        if split is None and size >= unreal.SPLIT_FROM:
            split = unreal.jobs(path, label, parts)
        jobs += split or [(path, label, None, size)]
    jobs.sort(key=lambda job: -job[3])
    return [(main_nso, "main", None, 0)] + jobs
