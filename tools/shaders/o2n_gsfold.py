# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Makes shaders.gsfold, the table beside a shader pack that lets the runtime
draw pass-through geometry shaders as plain draws (include/o2n/gsfold.h).

usage:
  o2n_gsfold.py <out shaders.gsfold> <glsl dir> [<glsl dir> ...]
  o2n_gsfold.py --update <shaders.gsfold> <glsl dir> [...]
  o2n_gsfold.py --show <key>.glsl[.gz] [...]

A <glsl dir> is the glsl/ folder of a shader build. Each shader there marked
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
    text = "mask " + show_value(mask) if mask else "no mask (viewport 0)"
    text += ", layer " + (show_value(layer) if layer else "0")
    if flags & FLAG_RELATIVE:
        text += ", plus the viewport"
    return text


def read_text(path):
    opener = gzip.open if path.endswith(".gz") else open
    with opener(path, "rb") as stream:
        return stream.read().decode("utf-8", errors="replace")


def fold_shader(folder, key, meta):
    """The entry of one shader of a folder."""
    source = os.path.join(folder, key + ".glsl.gz")
    if not os.path.isfile(source):
        source = os.path.join(folder, key + ".glsl")
    if not os.path.isfile(source):
        raise NoRecipe("no GLSL")
    return entry(int(key, 16), *recipe(read_text(source), meta))


def folds(dirs, log=sys.stderr, seen=None):
    """{key number: entry} over the folders' pass-through shaders. `seen`
    collects every such key, with a recipe or not."""
    table = {}
    for folder in dirs:
        for name in sorted(n for n in os.listdir(folder) if n.endswith(".json")):
            with open(os.path.join(folder, name)) as stream:
                meta = json.load(stream)
            if not (meta.get("stage") == "gs" and meta.get("gs_passthrough")):
                continue
            key = name[:-len(".json")]
            if seen is not None:
                seen.add(int(key, 16))
            try:
                table[int(key, 16)] = fold_shader(folder, key, meta)
            except NoRecipe as why:
                print("gsfold: %s keeps its geometry stage: %s" % (key, why), file=log)
    return table


def write_table(path, entries):
    """Sorted by key, replaced in one step."""
    if len(entries) > GSFOLD_MAX:
        raise ValueError("more than %d folds" % GSFOLD_MAX)
    part = path + ".tmp"
    with open(part, "wb") as out:
        out.write(HEADER.pack(GSFOLD_MAGIC, len(entries), 0))
        for key in sorted(entries):
            out.write(entries[key])
    os.replace(part, path)


def read_entries(data):
    """{key number: entry} of a table file's bytes."""
    if len(data) < HEADER.size or not data.startswith(GSFOLD_MAGIC):
        raise ValueError("not a geometry shader fold table")
    count = HEADER.unpack_from(data)[1]
    if len(data) != HEADER.size + count * ENTRY.size:
        raise ValueError("its size does not match its count")
    rows = (data[at:at + ENTRY.size] for at in range(HEADER.size, len(data), ENTRY.size))
    return {int.from_bytes(row[:8], "little"): row for row in rows}


def update_table(path, dirs, log=sys.stderr):
    """Rewrites the table from the folders, keeping what it had for shaders
    not in them; returns the number of entries."""
    seen = set()
    table = folds(dirs, log, seen)
    if os.path.isfile(path):
        with open(path, "rb") as stream:
            for key, old in read_entries(stream.read()).items():
                if key not in seen:
                    table[key] = old
    write_table(path, table)
    return len(table)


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
        entries = folds(rest)
        write_table(command, entries)
        out, count = command, len(entries)
    else:
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    print("gsfold: %d shader(s) in %s" % (count, out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
