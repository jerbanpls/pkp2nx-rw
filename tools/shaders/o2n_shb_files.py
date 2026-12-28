# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""What a shader build reads and writes in its work folder: whole files, and
the translated GLSL and its bindings in the store (o2n_shb_store.py)."""
import gzip
import json
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "host"))
from o2n_place import put_in_place  # noqa: E402
from o2n_shb_store import GLSL, NOTE  # noqa: E402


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


def put_text(path, text):
    """Replaces the file at path in one step."""
    part = path + ".tmp"
    with open(part, "w") as out:
        out.write(text)
    put_in_place(part, path)


def slurp(path):
    with open(path, "rb") as stream:
        return stream.read()


def pack_glsl(text):
    # No time stamp in the header: equal sources give equal bytes.
    return gzip.compress(text, 6, mtime=0)


def read_glsl(opts, key):
    """A shader's GLSL as bytes; None without one."""
    packed = opts.store.get(key, GLSL)
    return None if packed is None else gzip.decompress(packed)


def read_note(opts, key):
    """What the translator said of a shader (its bindings); None without it."""
    return parsed(opts.store.get(key, NOTE))


def parsed(data):
    """JSON of the store; None for none, or not whole."""
    try:
        return None if data is None else json.loads(data)
    except ValueError:
        return None
