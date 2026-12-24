# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Makes shaders.gsfold, the table beside a shader pack that lets the runtime
draw pass-through geometry shaders as plain draws (include/o2n/gsfold.h).

usage:
  o2n_gsfold.py <out shaders.gsfold> <work dir> [<work dir> ...]
  o2n_gsfold.py --update <shaders.gsfold> <work dir> [...]
  o2n_gsfold.py --show <key>.glsl[.gz] [...]

A <work dir> is one of o2n_shbuild.py. Each shader there marked
"gs_passthrough" gets an entry if o2n_gsfold_read.py finds its recipe;
otherwise a line on stderr says why and the console keeps its geometry stage.
--update keeps the entries of the existing table for shaders the folders do
not hold (a build of part of the game). --show prints recipes."""
import gzip
import json
import os
import struct
import sys

# Also when loaded by path or run with python -I.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from o2n_gsfold_read import (ADD, AND, CONST, F2I, F2U, FLAG_RELATIVE, LOAD,  # noqa: E402
                             MUL, OR, SAR, SHL, SHR, SUB, XOR, NoRecipe, recipe)
from o2n_shb_store import GLSL, NOTE, Store  # noqa: E402

# include/o2n/gsfold.h
GSFOLD_NAME = "shaders.gsfold"
GSFOLD_MAGIC = b"O2NGSFD1"
GSFOLD_MAX = 4096
GSFOLD_CODE = 112
GSFOLD_STACK = 8
HEADER = struct.Struct("<8sII")  # magic, count, 0
ENTRY = struct.Struct("<QBBB5s112s")  # key, flags, mask and layer code sizes
assert ENTRY.size == 128

SIGNS = {ADD: "+", SUB: "-", MUL: "*", SHL: "<<", SHR: ">>", SAR: ">>s", AND: "&",
         OR: "|", XOR: "^"}


def compile_value(value):
    """(stack code of a value, deepest the stack gets)."""
    kind = value[0]
    if kind == "const":
        return struct.pack("<BI", CONST, value[1]), 1
    if kind == "load":
        offset, depth = compile_value(value[2])
        return offset + bytes((LOAD, value[1])), depth
    if kind in ("f2i", "f2u"):
        inner, depth = compile_value(value[1])
        return inner + bytes((F2I if kind == "f2i" else F2U,)), depth
    if not isinstance(kind, int):
        raise NoRecipe("a value the code cannot hold (%s)" % kind)
    left, first = compile_value(value[1])
    right, second = compile_value(value[2])
    return left + right + bytes((kind,)), max(first, second + 1)


def entry(key, flags, mask, layer):
    """The 128 bytes of one shader; NoRecipe if its code does not fit."""
    codes, depth = [], 0
    for value in (mask, layer):
        code, needs = compile_value(value) if value else (b"", 0)
        codes.append(code)
        depth = max(depth, needs)
    size = sum(map(len, codes))
    if size > GSFOLD_CODE:
        raise NoRecipe("its code is %d bytes, more than %d" % (size, GSFOLD_CODE))
    if depth > GSFOLD_STACK:
        raise NoRecipe("its code needs %d words of stack" % depth)
    # struct pads the two byte fields with zeros.
    return ENTRY.pack(key, flags, len(codes[0]), len(codes[1]), b"", b"".join(codes))


def show_value(value):
    kind = value[0]
    if kind == "const":
        return "0x%x" % value[1]
    if kind == "load":
        return "c%d[%s]" % (value[1], show_value(value[2]))
    if kind in ("f2i", "f2u"):
        cast = "int" if kind == "f2i" else "uint"
        return "%s(%s)" % (cast, show_value(value[1]))
    return "(%s %s %s)" % (show_value(value[1]), SIGNS[kind], show_value(value[2]))


def describe(flags, mask, layer):
    parts = ["mask " + show_value(mask) if mask else "no mask (viewport 0)",
             "layer " + (show_value(layer) if layer else "0")]
    return ", ".join(parts + ["plus the viewport"] * bool(flags & FLAG_RELATIVE))


def read_text(path):
    opener = gzip.open if path.endswith(".gz") else open
    with opener(path, "rb") as stream:
        return stream.read().decode("utf-8", errors="replace")


def fold_shader(store, key, meta):
    """The entry of one shader of a store."""
    packed = store.get(key, GLSL)
    if packed is None:
        raise NoRecipe("no GLSL")
    text = gzip.decompress(packed).decode("utf-8", errors="replace")
    return entry(int(key, 16), *recipe(text, meta))


def passthrough_shaders(folder):
    """(store, key, its notes) of each pass-through geometry shader."""
    with Store(folder) as store:
        for key in store.keys(NOTE):
            meta = json.loads(store.get(key, NOTE))
            if meta.get("stage") == "gs" and meta.get("gs_passthrough"):
                yield store, key, meta


def folds(dirs, log=sys.stderr):
    """{key number: entry} over the folders' pass-through shaders; None for
    one without a recipe."""
    table = {}
    for folder in dirs:
        for store, key, meta in passthrough_shaders(folder):
            number = int(key, 16)
            try:
                table[number] = fold_shader(store, key, meta)
            except NoRecipe as why:
                table.setdefault(number)
                print("gsfold: %s keeps its geometry stage: %s" % (key, why), file=log)
    return table


def write_table(path, table):
    """Writes the entries there are, by key; the file is replaced in one step.
    Returns their number."""
    rows = [row for _key, row in sorted(table.items()) if row]
    if len(rows) > GSFOLD_MAX:
        raise ValueError("%d folds, and the runtime takes %d" % (len(rows), GSFOLD_MAX))
    with open(path + ".tmp", "wb") as out:
        out.write(HEADER.pack(GSFOLD_MAGIC, len(rows), 0) + b"".join(rows))
    os.replace(path + ".tmp", path)
    return len(rows)


def read_entries(data):
    """{key number: entry} of a table file's bytes."""
    if data[:8] != GSFOLD_MAGIC or len(data) < HEADER.size:
        raise ValueError("this is no table of folded geometry shaders")
    count, rows = HEADER.unpack_from(data)[1], data[HEADER.size:]
    if len(rows) != count * ENTRY.size:
        raise ValueError("a table of %d folds with %d bytes" % (count, len(rows)))
    return {ENTRY.unpack_from(rows, at)[0]: rows[at:at + ENTRY.size]
            for at in range(0, len(rows), ENTRY.size)}


def update_table(path, dirs, log=sys.stderr):
    """Rewrites the table from the folders, keeping what it had for shaders
    not in them; returns the number of entries."""
    fresh = folds(dirs, log)
    kept = {}
    if os.path.isfile(path):
        with open(path, "rb") as stream:
            kept = read_entries(stream.read())
    return write_table(path, {**kept, **fresh})


def show(paths):
    for path in paths:
        try:
            print("%s: %s" % (path, describe(*recipe(read_text(path)))))
        except NoRecipe as why:
            print("%s: no recipe: %s" % (path, why))


def main(argv):
    command, rest = (argv[0], argv[1:]) if argv else ("", [])
    if command == "--show" and rest:
        show(rest)
        return 0
    if command == "--update" and len(rest) > 1:
        out, count = rest[0], update_table(rest[0], rest[1:])
    elif rest and not command.startswith("-"):
        out, count = command, write_table(command, folds(rest))
    else:
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    print("gsfold: %d shader(s) in %s" % (count, out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
