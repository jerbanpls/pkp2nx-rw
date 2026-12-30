# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Makes a translated shader with loops keep fewer values at a time, without
changing what it computes (`@reorder` in an .edit file, o2n_shb_edit.py).

The GPU runs more groups of pixels at once the fewer registers a shader
needs, and in a long shader the loops are where most values wait. The steps,
none of which changes an operation or a value that counts:

  0. What nothing reads goes. The compiler finds only a part of it, and an
     edit before this one may have left much of it.
  1. `if (c) {A} X if (!c) {B}` becomes `if (c) {A X} else {X B}`: values that
     only the path not taken would need are not kept.
  2. What the loops do not need is worked out below them.
  3. A value made in a step or two from others the loops keep anyway is made
     where they use it.
  4. A cheap value that is needed above and below the loops is made twice.

It works on the translator's own style of GLSL: one statement a line, values
in temp_<n>, blocks with their braces on lines of their own."""
import re

NAME = re.compile(r"\btemp_\d+\b")
ASSIGN = re.compile(r"(temp_\d+) = (.*);$")
DECLARE = re.compile(r"    ((?:precise )?\w+) (temp_\d+);$")
CALL = re.compile(r"(?:fun\d+|o2n_\w+)\((.*)\);$")
COPY = re.compile(r"temp_\d+|-?[\d.]+(E-?\d+)?|true|false|undef|\(undef != 0\)|"
                  r"\w+To\w+\((temp_\d+|undef)\)")
LOOKUP = re.compile(r"\b(tex\w*|image\w*)\(")
WRITES = re.compile(r"\b(imageStore|imageAtomic\w*|atomic\w+|discard)\b")
WORK = re.compile(r"\bfma\b|sqrt\(|\b(?:exp2|log2|sin|cos|atan|trunc|roundEven|pow)\(|"
                  r"in_attr| [-+*/&|^] | >> | << | \? ")
IN_LOOPS = 80000    # temp_<n> made again in the loops is temp_<IN_LOOPS + n>
BELOW = 90000       # and below them temp_<BELOW + n>
JOIN_WORK = 3       # statements that may be doubled when two paths are joined
LOOP_WORK = 8       # operations a loop may do again for a value it no longer keeps
BELOW_WORK = 40     # the same for a value below the loops, where it is made once


class ReorderError(ValueError):
    """The shader is not one this can work on."""


class If:
    """if (test) {then} else {other}"""

    def __init__(self, test, then, other):
        self.test, self.then, self.other = test, then, other


class Loop:
    """do {body} while (...);"""

    def __init__(self, body, tail):
        self.body, self.tail = body, tail


# --- the shader as a tree ----------------------------------------------------------


def parse(lines, at, depth):
    """The statements from line `at` on that are `depth` blocks deep, and the
    line after them."""
    pad, out = "    " * depth, []

    def block(start):
        if lines[start] != pad + "{":
            raise ReorderError("line %d: want '{'" % start)
        body, end = parse(lines, start + 1, depth + 1)
        if lines[end] != pad + "}":
            raise ReorderError("line %d: want '}'" % end)
        return body, end + 1

    while at < len(lines) and lines[at].startswith(pad):
        text = lines[at][len(pad):]
        if text.startswith("if (") and text.endswith(")"):
            then, at = block(at + 1)
            other = []
            if lines[at] == pad + "else":
                other, at = block(at + 1)
            out.append(If(text[4:-1], then, other))
        elif text == "do":
            body, at = block(at + 1)
            tail = lines[at][len(pad):]
            if not re.fullmatch(r"while \(.*\);", tail):
                raise ReorderError("line %d: want 'while'" % at)
            out.append(Loop(body, tail))
            at += 1
        elif text.endswith(";") and not text.startswith((" ", "while", "for")):
            out.append(text)
            at += 1
        else:
            raise ReorderError("line %d: '%s' is not known here" % (at, text))
    return out, at


def show(nodes, depth):
    """parse, backwards."""
    pad, out = "    " * depth, []
    for node in nodes:
        if isinstance(node, If):
            out += [pad + "if (" + node.test + ")", pad + "{"] + show(node.then, depth + 1)
            out.append(pad + "}")
            if node.other:
                out += [pad + "else", pad + "{"] + show(node.other, depth + 1) + [pad + "}"]
        elif isinstance(node, Loop):
            out += [pad + "do", pad + "{"] + show(node.body, depth + 1)
            out += [pad + "}", pad + node.tail]
        else:
            out.append(pad + node)
    return out


def plain(nodes):
    """Every statement in the nodes, and the tests as ('', test)."""
    for node in nodes:
        if isinstance(node, If):
            yield "", node.test
            yield from plain(node.then)
            yield from plain(node.other)
        elif isinstance(node, Loop):
            yield from plain(node.body)
            yield "", node.tail
        else:
            found = ASSIGN.match(node)
            yield (found[1], found[2]) if found else ("", node)
            # The translator's own functions give their results in arguments.
            if call := CALL.match(node):
                for name in call[1].split(", "):
                    if NAME.fullmatch(name):
                        yield name, ""


def traffic(node):
    """(names read, names written) of a node. A block may leave a value as it
    was, so what it writes counts as read, too."""
    reads, writes = set(), set()
    for name, value in plain([node]):
        reads.update(NAME.findall(value))
        if name:
            writes.add(name)
    return (reads if isinstance(node, str) else reads | writes), writes


def only_values(node):
    """Does the node do nothing but give values to names?"""
    if isinstance(node, If):
        return all(map(only_values, node.then + node.other))
    return not isinstance(node, Loop) and bool(ASSIGN.match(node) or CALL.match(node))


def has_loop(node):
    return isinstance(node, Loop) or (
        isinstance(node, If) and any(map(has_loop, node.then + node.other)))


def first_loop(nodes):
    return next(at for at, node in enumerate(nodes) if has_loop(node))


# --- 0: what nothing reads ---------------------------------------------------------


def drop_unread(nodes, live):
    """(the nodes without the values that nothing reads, the names whose value
    is read from here on). `live`: the names that are read after the nodes."""
    out, live = [], set(live)
    for node in reversed(nodes):
        if isinstance(node, If):
            then, before_then = drop_unread(node.then, live)
            other, before_other = drop_unread(node.other, live)
            if not then and not other:
                continue
            node = If(node.test, then, other)
            live = before_then | before_other | set(NAME.findall(node.test))
        elif isinstance(node, Loop):
            node, live = drop_unread_in_loop(node, live)
        else:
            reads, writes = traffic(node)
            if only_values(node) and not writes & live:
                continue
            if ASSIGN.match(node):
                live -= writes
            live |= reads
        out.append(node)
    return out[::-1], live


def drop_unread_in_loop(loop, live):
    """A round may read what any other one wrote, so in a loop only names go
    that are read nowhere in it, nor after it."""
    def without(nodes, read):
        out = []
        for node in nodes:
            if isinstance(node, If):
                node = If(node.test, without(node.then, read), without(node.other, read))
                if not node.then and not node.other:
                    continue
            elif isinstance(node, Loop):
                node = Loop(without(node.body, read), node.tail)
            elif only_values(node) and not traffic(node)[1] & read:
                continue
            out.append(node)
        return out

    while True:
        read = live | {name for _name, value in plain([loop]) for name in NAME.findall(value)}
        smaller = Loop(without(loop.body, read), loop.tail)
        if show([smaller], 0) == show([loop], 0):
            return loop, read
        loop = smaller


# --- 1: paths of equal tests -------------------------------------------------------


def test_name(test):
    """(name, is it negated) of a test of one bool; (None, ...) for others."""
    negated = False
    while True:
        inner = re.fullmatch(r"!\((.*)\)", test) or re.fullmatch(r"!(temp_\d+)", test)
        if not inner:
            return (test if NAME.fullmatch(test) else None), negated
        test, negated = inner[1], not negated


def join_paths(nodes):
    for node in nodes:
        if isinstance(node, If):
            join_paths(node.then)
            join_paths(node.other)
        elif isinstance(node, Loop):
            join_paths(node.body)
    at = 0
    while at < len(nodes):
        while isinstance(nodes[at], If) and join_next(nodes, at):
            pass
        at += 1


def join_next(nodes, at):
    """Joins the If at `at` with the next one of the same test, taking the
    statements between them into both paths. False: that cannot be done."""
    first = nodes[at]
    name, negated = test_name(first.test)
    end, work = at + 1, 0
    while end < len(nodes) and isinstance(nodes[end], str):
        found = ASSIGN.match(nodes[end])
        if not found or LOOKUP.search(found[2]):
            return False
        work += not COPY.fullmatch(found[2])
        end += 1
    if not name or work > JOIN_WORK or end == len(nodes) or isinstance(nodes[end], Loop):
        return False
    second, between = nodes[end], nodes[at + 1:end]
    name2, negated2 = test_name(second.test)
    whole = first.then + first.other + between
    if name2 != name or any(name in traffic(n)[1] for n in whole):
        return False
    if any(not value.startswith("while") and re.match(r"(return|discard|break)\b", value)
           for _name, value in plain(first.then + first.other)):
        return False
    then, other = second.then, second.other
    if negated != negated2:
        then, other = other, then
    first.then = first.then + between + then
    first.other = first.other + between + other
    del nodes[at + 1:end + 1]
    join_paths(first.then)
    join_paths(first.other)
    return True


# --- 2: below the loops ------------------------------------------------------------


def sink(nodes, loop):
    """Moves what the loops do not need below them."""
    kept_reads, kept_writes = map(set, traffic(nodes[loop]))
    stay, below = [], []
    for node in reversed(nodes[:loop]):
        reads, writes = traffic(node)
        if (only_values(node) and not writes & kept_reads and not writes & kept_writes and
                not reads & kept_writes):
            below.append(node)
        else:
            stay.append(node)
            kept_reads |= reads
            kept_writes |= writes
    nodes[:loop + 1] = stay[::-1] + [nodes[loop]] + below[::-1]


# --- 3 and 4: values made again ----------------------------------------------------


class Above:
    """The values that one top level statement above the loops makes, and
    nothing else: the ones that can be made again."""

    def __init__(self, nodes, loop):
        self.value, self.place, self.last, count = {}, {}, {}, {}
        for at, node in enumerate(nodes):
            for name, value in plain([node]):
                if name:
                    count[name] = count.get(name, 0) + 1
                    self.last[name] = at
                    if at < loop and isinstance(node, str) and value:
                        self.value[name], self.place[name] = value, at
        self.value = {n: v for n, v in self.value.items() if count[n] == 1}
        self.reads = {n: set(NAME.findall(v)) for n, v in self.value.items()}
        self.cost = {n: len(WORK.findall(v)) for n, v in self.value.items()}
        # What the code below the loops takes from above them.
        self.below = {n for n in set().union(*(traffic(n)[0] for n in nodes[loop + 1:]))
                      if self.last.get(n, loop) < loop}

    def inputs(self, name):
        return self.reads[name]

    def waiting(self, kept):
        """All values that go through the loops when they need `kept`."""
        return kept | {n for n in self.below - kept if not self.make(n, kept, BELOW_WORK)}

    def can(self, name):
        """Would making it again give the same? Not when one of its inputs is
        written after it. A texture read is not worth it."""
        return (name in self.value and not LOOKUP.search(self.value[name]) and
                all(self.last.get(n, -1) < self.place[name] for n in self.inputs(name)))

    def work(self, names):
        return sum(self.cost[n] for n in names)

    def ways(self, name, kept, limit):
        """Every (what has to be made for `name`, what has to be kept for that
        on top of `kept`) of no more than `limit` operations, going back one
        value at a time."""
        made = {name}
        while self.can(name) and self.work(made) <= limit:
            missing = set().union(*map(self.inputs, made)) - made - kept
            yield set(made), missing
            more = [n for n in missing if self.can(n) and self.work(made | {n}) <= limit]
            if not more:
                return
            made.add(max(more, key=self.place.get))

    def make(self, name, kept, limit):
        """What has to be made for `name` out of the `kept` ones alone, or None."""
        return next((made for made, missing in self.ways(name, kept, limit) if not missing), None)

    def statements(self, names, new):
        """The assignments for the names, in order, to their new names."""
        return [renamed("%s = %s;" % (n, self.value[n]), new)
                for n in sorted(names, key=self.place.get)]


def renamed(text, new):
    return NAME.sub(lambda m: new.get(m[0], m[0]), text)


def make_before_use(nodes, names, new, statements):
    """The nodes with the names read under their new ones, made just before.
    `statements` gives the assignments for a set of names."""
    out = []
    for node in nodes:
        if isinstance(node, Loop):
            tail = names & set(NAME.findall(node.tail))
            out.append(Loop(make_before_use(node.body, names, new, statements) +
                            statements(tail), renamed(node.tail, new)))
            continue
        text = node.test if isinstance(node, If) else node
        out += statements(names & set(NAME.findall(text)))
        if isinstance(node, If):
            out.append(If(renamed(text, new),
                          make_before_use(node.then, names, new, statements),
                          make_before_use(node.other, names, new, statements)))
        else:
            out.append(renamed(text, new))
    return out


def make_in_loops(nodes, loop):
    """Makes values the loops keep out of others they keep, where they use
    them. Returns {name: new name}."""
    above = Above(nodes, loop)
    reads, writes = traffic(nodes[loop])
    needed = {n for n in reads - writes if n in above.value}
    kept = reads - writes
    waiting = above.waiting(kept)
    while True:
        groups = {}
        for name in needed & kept:
            for _made, missing in above.ways(name, kept - {name}, LOOP_WORK):
                groups.setdefault(frozenset(missing), set()).add(name)
        moves = []
        for extra, names in groups.items():
            after = (kept - names) | extra
            # They may have been counting on each other.
            if all(above.make(n, after, LOOP_WORK) for n in needed - after):
                then = above.waiting(after)
                if len(then) < len(waiting):
                    first = min(map(above.place.get, names))
                    moves.append((len(then), first, sorted(extra), after, then))
        if not moves:
            break
        kept, waiting = min(moves, key=lambda move: move[:3])[3:]
    gone = needed - kept
    ways = {n: above.make(n, kept, LOOP_WORK) for n in gone}
    new = {n: "temp_%d" % (IN_LOOPS + int(n[5:])) for way in ways.values() for n in way}

    def statements(names):
        return above.statements(set().union(*(ways[n] for n in names)), new)

    # Under their new names only where the loops read them.
    for_loops = {n: new[n] for n in gone}
    nodes[loop:loop + 1] = make_before_use([nodes[loop]], gone, for_loops, statements)
    return new


def make_below(nodes, loop):
    """Values that only wait for what comes below the loops are made again
    there. Returns {name: new name}."""
    above = Above(nodes, loop)
    reads, writes = traffic(nodes[loop])
    again = set()
    for name in above.below - reads:
        way = above.make(name, reads - writes, BELOW_WORK)
        if way:
            again |= way
    new = {n: "temp_%d" % (BELOW + int(n[5:])) for n in again}
    out, there = [], set()
    for node in nodes[loop + 1:]:
        need, todo = set(), [n for n in traffic(node)[0] if n in new]
        while todo:
            name = todo.pop()
            if name not in need | there:
                need.add(name)
                todo += [n for n in above.inputs(name) if n in new]
        there |= need
        out += above.statements(need, new)
        out += make_before_use([node], set(), new, lambda _names: [])
    nodes[loop + 1:] = out
    return new


# --- the whole ---------------------------------------------------------------------


def indented(lines, depth):
    """The lines, each as far in as its braces say: an edit's lines are not."""
    out = []
    for line in map(str.strip, lines):
        depth -= line == "}"
        out.append("    " * depth + line)
        depth += line == "{"
    return out


def reorder(glsl):
    """The shader's GLSL in the new order. ReorderError: it does not fit."""
    lines = glsl.rstrip("\n").split("\n")
    try:
        start = lines.index("void main()") + 2
    except ValueError:
        raise ReorderError("no main()") from None
    kinds = {}
    while start < len(lines) and (found := DECLARE.match(lines[start])):
        kinds[found[2]] = found[1]
        start += 1
    lines[start:] = indented(lines[start:], 1)
    nodes, end = parse(lines, start, 1)
    if lines[end:] != ["}"]:
        raise ReorderError("more than main() at the end")
    if WRITES.search(glsl):
        raise ReorderError("writes more than its outputs")
    nodes = drop_unread(nodes, set())[0]
    join_paths(nodes)
    if not any(map(has_loop, nodes)):
        raise ReorderError("no loop")
    if not all(map(only_values, nodes[:first_loop(nodes)])):
        raise ReorderError("something other than values is made above the loops")
    if any(int(name[5:]) >= IN_LOOPS for name in kinds):
        raise ReorderError("too many values")
    sink(nodes, first_loop(nodes))
    for make in (make_in_loops, make_below):
        new = make(nodes, first_loop(nodes))
        lines[start:start] = ["    %s %s;" % (kinds[n], new[n])
                              for n in sorted(new, key=lambda n: int(n[5:]))]
        start += len(new)
    return "\n".join(lines[:start] + show(nodes, 1) + ["}"]) + "\n"
