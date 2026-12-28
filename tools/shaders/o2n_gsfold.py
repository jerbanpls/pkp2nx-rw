# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Makes shaders.gsfold, the table beside a shader pack that lets the runtime
draw pass-through geometry shaders as plain draws.

usage:
  o2n_gsfold.py <out shaders.gsfold> <work dir> [<work dir> ...]
  o2n_gsfold.py --update <shaders.gsfold> <work dir> [...]
  o2n_gsfold.py --show <file.glsl or .glsl.gz> [...]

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
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "host"))
from o2n_place import put_in_place  # noqa: E402
from o2n_shb_store import GLSL, NOTE, Store  # noqa: E402

# the runtime knows the name (src/common/remove.c)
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

# The kinds of value that the code has a step for: the step, and how --show
# writes the value with its number and its operands put in.
STEPS = {"const": (struct.Struct("<BI"), CONST, "0x%x"),
         "load": (struct.Struct("<BB"), LOAD, "c%d[%s]"),
         "f2i": (struct.Struct("<B"), F2I, "int(%s)"),
         "f2u": (struct.Struct("<B"), F2U, "uint(%s)")}
STEPS.update((step, (struct.Struct("<B"), step, "(%s " + sign + " %s)"))
             for step, sign in SIGNS.items())


def taken_apart(value):
    """(the numbers, the operands) of a value; an operand is a value too."""
    numbers = [part for part in value[1:] if not isinstance(part, tuple)]
    return numbers, value[1 + len(numbers):]


def compile_value(value):
    """(stack code of a value, deepest the stack gets)."""
    if value[0] not in STEPS:
        raise NoRecipe("a value the code cannot hold (%s)" % value[0])
    layout, step, _text = STEPS[value[0]]
    numbers, operands = taken_apart(value)
    code, depth = b"", 1
    for waiting, operand in enumerate(operands):  # those before it wait on the stack
        its_code, its_depth = compile_value(operand)
        code += its_code
        depth = max(depth, waiting + its_depth)
    return code + layout.pack(step, *numbers), depth


def entry(key, folded):
    """The 128 bytes of one shader with this recipe; NoRecipe if its code does
    not fit."""
    flags, mask, layer = folded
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
    if value[0] not in STEPS:
        raise TypeError("not a value of the code: %r" % (value,))
    numbers, operands = taken_apart(value)
    return STEPS[value[0]][2] % (*numbers, *map(show_value, operands))


def describe(folded):
    """A recipe in words, for --show."""
    flags, mask, layer = folded
    said = "mask " + show_value(mask) if mask else "no mask (viewport 0)"
    said += ", layer " + (show_value(layer) if layer else "0")
    return said + ", plus the viewport" if flags & FLAG_RELATIVE else said


def glsl_text(data, packed):
    """The text in a GLSL file's bytes, which may be packed with gzip."""
    return (gzip.decompress(data) if packed else data).decode("utf-8", errors="replace")


def fold_shader(store, key, meta):
    """The entry of one shader of a store."""
    glsl = store.get(key, GLSL)
    if glsl is None:
        raise NoRecipe("no GLSL")
    return entry(int(key, 16), recipe(glsl_text(glsl, packed=True), meta))


def passthrough_shaders(folder):
    """(store, key, its notes) of each pass-through geometry shader."""
    with Store(folder) as store:
        for key in store.keys(NOTE):
            meta = json.loads(store.get(key, NOTE))
            if meta.get("stage") == "gs" and meta.get("gs_passthrough"):
                yield store, key, meta


def folds(dirs):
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
                print("gsfold: %s keeps its geometry stage: %s" % (key, why), file=sys.stderr)
    return table


def write_table(path, table):
    """Writes the entries there are, by key; the file is replaced in one step.
    Returns their number."""
    rows = [row for _key, row in sorted(table.items()) if row]
    if len(rows) > GSFOLD_MAX:
        raise ValueError("%d folds, and the runtime takes %d" % (len(rows), GSFOLD_MAX))
    with open(path + ".tmp", "wb") as out:
        out.write(HEADER.pack(GSFOLD_MAGIC, len(rows), 0) + b"".join(rows))
    put_in_place(path + ".tmp", path)
    return len(rows)


def read_table(path):
    """{key number: entry} of a table file; nothing where there is none."""
    if not os.path.exists(path):
        return {}
    with open(path, "rb") as stream:
        data = stream.read()
    if data[:8] != GSFOLD_MAGIC or len(data) < HEADER.size:
        raise ValueError("this is no table of folded geometry shaders")
    count, rows = HEADER.unpack_from(data)[1], data[HEADER.size:]
    if len(rows) != count * ENTRY.size:
        raise ValueError("a table of %d folds with %d bytes" % (count, len(rows)))
    return {ENTRY.unpack_from(rows, at)[0]: rows[at:at + ENTRY.size]
            for at in range(0, len(rows), ENTRY.size)}


def update_table(path, dirs):
    """Rewrites the table from the folders, keeping what it had for shaders
    not in them; returns the number of entries."""
    fresh = folds(dirs)
    return write_table(path, {**read_table(path), **fresh})


def show(paths):
    for path in paths:
        try:
            with open(path, "rb") as stream:
                text = glsl_text(stream.read(), packed=path.endswith(".gz"))
            print("%s: %s" % (path, describe(recipe(text))))
        except NoRecipe as why:
            print("%s: no recipe: %s" % (path, why))


def main():
    command, *rest = sys.argv[1:] or [""]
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
    sys.exit(main())
