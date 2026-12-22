# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The files of a shader build's work folder: whole-file reads and writes,
and the translated GLSL, which is kept gzipped."""
import concurrent.futures as cf
import gzip
import json
import os
import sys


def die(msg):
    sys.exit("o2n_shbuild: " + msg)


def read_json(path):
    """The parsed file; None when it is absent or not whole JSON (a machine
    that stops early can leave an empty file or one full of zeros)."""
    try:
        with open(path) as stream:
            return json.load(stream)
    except (OSError, ValueError):
        return None


def nonempty(path):
    """True for a file with at least one byte."""
    try:
        size = os.path.getsize(path)
    except OSError:
        size = 0
    return size > 0


def put_text(path, text):
    """Replaces the file at path in one step."""
    part = path + ".tmp"
    with open(part, "w") as out:
        out.write(text)
    os.replace(part, path)


def put_bytes(path, data):
    part = path + ".tmp"
    with open(part, "wb") as out:
        out.write(data)
    os.replace(part, path)


def slurp(path):
    with open(path, "rb") as stream:
        return stream.read()


def plain_path(opts, key):
    """Where the translator writes a shader's GLSL."""
    return os.path.join(opts.work, "glsl", key + ".glsl")


def glsl_gz(opts, key):
    """Where that GLSL is kept."""
    return plain_path(opts, key) + ".gz"


def put_glsl(opts, key, text):
    # No time stamp in the header: equal sources give equal files.
    put_bytes(glsl_gz(opts, key), gzip.compress(text, 6, mtime=0))


def read_glsl(opts, key):
    """A shader's GLSL as bytes, packed or still plain; None without one."""
    packed, plain = glsl_gz(opts, key), plain_path(opts, key)
    if os.path.exists(packed):
        return gzip.decompress(slurp(packed))
    return slurp(plain) if os.path.exists(plain) else None


def pack_all_glsl(opts, keys):
    """Gzips whatever plain GLSL the keys still have, and removes it."""
    def squeeze(key):
        plain = plain_path(opts, key)
        if os.path.exists(plain):
            put_glsl(opts, key, slurp(plain))
            os.unlink(plain)

    with cf.ThreadPoolExecutor(opts.j) as pool:
        for _ in pool.map(squeeze, keys):
            pass
