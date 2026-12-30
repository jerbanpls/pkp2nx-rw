# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Small edits of the game's own shaders, custom_shaders/<new key>.edit: the
result is made here from the user's game, so only our own lines are in the
source tree. '#' starts a comment line; then, any number of times:

  @after <line>     the lines below it go in after this one
  @replace <line>   the lines below it stand in for this one
  @reorder          the whole shader, after the other steps, in an order that
                    keeps fewer values at a time (o2n_shb_reorder.py)

<line> is a whole line of the translated shader without its indentation. It
has to be there exactly once."""
from o2n_shb_reorder import ReorderError, reorder

EDIT = ".edit"
STEPS = ("@after", "@replace")
REORDER = "@reorder"


class EditError(ValueError):
    """The edit file is wrong, or does not fit the shader."""


def read_edit(text):
    """[(step, line, new lines)] of an edit file."""
    steps = []
    for number, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if line == REORDER:
            steps.append((REORDER, "", []))
        elif line.startswith("@"):
            step, _, anchor = line.partition(" ")
            if step not in STEPS or not anchor.strip():
                raise EditError("line %d: want '@after <line>', '@replace <line>' "
                                "or '@reorder'" % number)
            steps.append((step, anchor.strip(), []))
        elif line and not line.startswith("#"):
            if not steps or steps[-1][0] == REORDER:
                raise EditError("line %d: does not belong to an @ line" % number)
            steps[-1][2].append(line)
    if not steps:
        raise EditError("no @ line")
    return steps


def apply_edit(glsl, text):
    """The shader's GLSL with the edits; EditError when one does not fit."""
    steps = read_edit(text)
    lines = glsl.splitlines()
    bare = [line.strip() for line in lines]
    added, dropped = {}, set()
    for step, anchor, new in steps:
        if step == REORDER:
            continue
        places = [at for at, line in enumerate(bare) if line == anchor]
        if len(places) != 1:
            raise EditError("'%s' is in the shader %d times, not once" % (anchor, len(places)))
        if places[0] in added:
            raise EditError("'%s' is edited twice" % anchor)
        added[places[0]] = new
        if step == "@replace":
            dropped.add(places[0])
    out = []
    for at, line in enumerate(lines):
        if at not in dropped:
            out.append(line)
        out += added.get(at, [])
    glsl = "\n".join(out) + "\n"
    if any(step == REORDER for step, _anchor, _new in steps):
        try:
            return reorder(glsl)
        except ReorderError as error:
            raise EditError(str(error)) from None
    return glsl
