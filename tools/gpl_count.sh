#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Counts the lines of upstream Ounce2NX (traumzip and those who sent code there,
# MIT) that are still in the tree. Usage: tools/gpl_count.sh [-v | -b] [-w]
# [-f <git folder>] [folder or file ...], default: the whole project without
# other people's code. Prints "upstream blocks total path" per file and a sum;
# blocks: how many of the lines stand in pieces of 3 or more. -v also prints the
# lines, -b only those pieces with their line numbers. -n prints nothing but
# "path:line:kind:text" for each line.
# -w counts machine code instead: the words our patch files write that upstream's
# patch files for the same game write too, in runs of 4 or more.
# -f counts, instead, pieces of 3 or more lines that stand anywhere in another
# repository's main branch: code that was moved, or ported from a fork, is
# blamed on whoever committed it here, so blame does not show it.
#
# Blame at HEAD is not enough: a file put back to its upstream text after a
# rewrite is blamed on the commit that put it back. So each file is compared
# with its text before the rewrite rounds: a line counts when upstream wrote it
# there and it is still in place. Files without such a text use blame at HEAD.
# A file cut into parts (x.c that includes "x/part.c") is compared as one text, or
# a line would leave the count by being moved; each part has its own row.
# Lines of 12 characters or fewer are left out (braces and short statements
# match by chance), and of a patch all but the lines it adds: the others are the
# text of the project that it changes.
#
# Not every line that is left can be written another way, so each has a kind (-v
# shows its letter), and the sums keep them apart:
#   w work          what the program does
#   h head          first lines of functions, plain declarations
#   c comment
#   d declaration   what a header offers: names, numbers, layouts. Some are our choice
#   s setting       build files, settings, documents
#   f fixed         includes and imports, guards, licence lines, everyday error checks,
#                   and the game's own interface (nvn_abi.h)
# w, h and c are what a rewrite is about. In doubt a line is not "fixed".
# Ryujinx's shader library is not looked at: it is Ryujinx's (MIT), and credited there.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
exec python3 -I - "$@" <<'PY'
import collections, concurrent.futures, re, subprocess, sys

BEFORE = [("src/common/", "9b3df82"), ("src/settings/", "c8f56f5"), ("src/gui/", "c8f56f5"),
          ("src/", "1827c75"), ("include/", "1827c75"), ("", "c000651")]
KINDS = re.compile(r"(\.(c|h|cpp|hpp|cc|s|S|py|sh|md|cs|csproj|cmake|glsl|ini|inc|patch|json|yml|template)|/?Makefile|CMakeLists\.txt)$")
# Other people's code with its own licence, and texts that only name them.
OTHERS = ("third_party/", "assets/", "src/runtime/shaders/ffx")
# In those folders, but written for Ounce2NX.
ADDED = re.compile(r"third_party/(deko3d/(o2n[^/]*|README\.md)|ryujinx-shader/README\.md|lsfg-deko3d/README\.md)$")
AUTHORS = ("traumzip", "P4rfa1t", "arthur@moebios")

def git(*args):
    p = subprocess.run(["git", *args], capture_output=True)
    return p.stdout.decode("utf-8", "replace") if p.returncode == 0 else None

def blame(rev, path):
    """[(line, upstream wrote it)] or None if the file is not in rev."""
    text, rows, mail = git("blame", "-w", "--line-porcelain", rev, "--", path), [], ""
    if text is None:
        return None
    for line in text.split("\n"):
        if line.startswith("author-mail"):
            mail = line
        elif line.startswith("\t"):
            rows.append((line[1:], any(a in mail for a in AUTHORS)))
    return rows

def kept(old, new):
    """(index in old, index in new) of the lines a line diff (spaces ignored) leaves in place."""
    squeeze = lambda t: re.sub(r"\s+", "", t)
    a, b = [squeeze(t) for t in old], [squeeze(t) for t in new]
    import os, tempfile
    with tempfile.TemporaryDirectory() as d:
        for name, rows in (("a", a), ("b", b)):
            with open(os.path.join(d, name), "w") as f:
                f.write("".join(t + "\n" for t in rows))
        out = subprocess.run(["diff", "--minimal", "--unchanged-line-format==", "--old-line-format=-",
                              "--new-line-format=+", os.path.join(d, "a"), os.path.join(d, "b")],
                             capture_output=True, text=True).stdout
    pairs, i, j = [], 0, 0
    for mark in out:
        if mark == "=":
            pairs.append((i, j))
        i += mark in "=-"
        j += mark in "=+"
    return pairs

TYPE = r"(?:static |const |extern |volatile |inline |struct |enum |unsigned |typedef )*[A-Za-z_][\w:<>]*[ *&]+"
FIXED = re.compile(r"#\s*(include|ifndef|ifdef|if|elif|else|endif|pragma|version)\b|#!|import |from \S+ import |using [\w.]+;"
                   r"|(//|#|/?\*)?\s*(SPDX-|Copyright)"
                   r"|if \(!\w+\)( return( \w+)?;| \{)?$|if \(R_(FAILED|SUCCEEDED)\(\w+\)\)( return \w+;| \{)?$"
                   r"|return (false|true|NULL|nullptr|None|-?\w{1,3});$|\} else \{$|if __name__ ==|sys\.exit\(main\(|set -euo pipefail")
CODE = (".c", ".cpp", ".cc", ".cs", ".s", ".S", ".glsl", ".patch", ".h", ".hpp", ".inc", ".py", ".sh")

def comments(path, now):
    """The lines that are nothing but a comment."""
    out, inside = set(), None
    marks = ("#",) if path.endswith((".py", ".sh", "akefile")) else ("//", "/*", "*/")
    for n, line in enumerate(now):
        t = line.strip()
        if inside:
            out.add(n)
            if inside in t:
                inside = None
        elif t.startswith(marks) or path.endswith((".s", ".S")) and t.startswith("//"):
            out.add(n)
            if t.startswith("/*") and "*/" not in t:
                inside = "*/"
        elif path.endswith(".py") and re.match(r'[rf]?"""', t):
            out.add(n)
            if t.count('"""') == 1:
                inside = '"""'
    return out

def kind(path, text, comment):
    t = text[1:].strip() if path.endswith(".patch") else text.strip()
    if FIXED.match(t) or path.endswith("o2n/nvn_abi.h"):
        return "f"
    if comment or t.startswith(("//", "/*")):
        return "c"
    if path.endswith((".h", ".hpp")) and not path.startswith("src/runtime/nvn_priv"):
        return "d"
    if not path.endswith(CODE):
        return "s"
    if re.match(TYPE + r"\w+(\[[^]]*\])*(, \*?\w+(\[[^]]*\])*)*;$", t) and not t.startswith(("return", "goto", "delete")):
        return "h"
    if text[:1].isalpha() and re.search(r"\)\s*(const)?\s*\{?$|,$|\);$|^def .*:$|^class .*:$", t):
        return "h"
    return "w"

def long(text):
    return len(re.sub(r"[ \t]", "", text)) > 12

def added(path, text):
    return not path.endswith(".patch") or text[:1] == "+" and text[:4] != "+++ "

def pieces(marks, now):
    """[(first line, last line, counted lines)] of the pieces of 3 or more: upstream's lines with nothing of ours between."""
    out, run = [], []
    for n, text in enumerate(now + ["end of the file"]):
        if marks.get(n):
            run.append(n)
        elif (long(text) or n == len(now)) and run:
            counted = [k for k in run if long(now[k])]
            if len(counted) >= 3:
                out.append((run[0] + 1, run[-1] + 1, len(counted)))
            run = []
    return out

def count(path):
    """[(file, its number of lines, [(kind, line, text)], its pieces)]: one row, or one for each part."""
    rows = whole(path)
    now = [t for _, _, t in rows]
    rev = next((r for p, r in BEFORE if path.startswith(p)), None)
    old = blame(rev, path) if rev else None
    if old:
        marks = {j: old[i][1] for i, j in kept([t for t, _ in old], now)}
    else:
        marks = {j: up for j, (_, up) in enumerate(blame("HEAD", path) or [])}
    marks = {j: up for j, up in marks.items() if up and j < len(now) and added(path, now[j])}
    said, out = comments(path, now), {f: (f, [], []) for f, _, _ in rows}
    for j in sorted(marks):
        if long(now[j]):
            out[rows[j][0]][1].append((kind(path, now[j], j in said), rows[j][1], now[j]))
    for first, last, n in pieces(marks, now):
        file, line, text = rows[first - 1]
        out[file][2].append((line, line + last - first, n, text))
    size = collections.Counter(f for f, _, _ in rows)
    return [(f, size[f], found, runs) for f, found, runs in out.values()]

def whole(path):
    """[(file, line number, text)] of a file with its parts in place."""
    rows = []
    for n, text in enumerate((git("show", "HEAD:" + path) or "").splitlines(), 1):
        part = re.match(r'#include "(\w+/\w+\.c)"$', text)
        if part and part[1].startswith(path.rsplit("/", 1)[-1][:-2] + "/"):
            rows += whole(path.rsplit("/", 1)[0] + "/" + part[1])
        else:
            rows.append((path, n, text))
    return rows

def words(text):
    """The machine words a patch file writes, in its order: new code, and changes to the game's."""
    code, game = [], []
    for line in text.splitlines():
        m = re.match(r"code\s*=\s*cave\+0x[0-9a-fA-F]+\s+(.*)", line)
        if m:
            code += m[1].lower().split()
        m = re.match(r"patch\s*=\s*(?:@\S+\s+)?(\w+)\+0x[0-9a-fA-F]+\s+\S+\s+(\S+)", line)
        if m:
            (code if m[1] == "cave" else game).append(m[2].lower())
    return code, game

def runs_of(lists, least):
    return {tuple(t[i:i + least]) for t in lists for i in range(len(t) - least + 1)}

def shared(ours, known, least):
    """Which of our items stand in runs of `least` or more that are in known (from runs_of)."""
    hit = set()
    for i in range(len(ours) - least + 1):
        if tuple(ours[i:i + least]) in known:
            hit.update(range(i, i + least))
    return hit

def count_words():
    old = {}
    for rev in ("upstream/main", "c000651"):
        for f in (git("ls-tree", "-r", "--name-only", rev, "games/pokopia") or "").split("\n"):
            if f.endswith(".ini"):
                old.setdefault(f.rsplit("/", 1)[-1], []).append(words(git("show", rev + ":" + f)))
    if not old:
        sys.exit("no upstream patch files: fetch the remote \"upstream\"")
    old_code = runs_of([w[0] for lists in old.values() for w in lists], 4)
    old_game = runs_of([w[1] for lists in old.values() for w in lists], 1)
    sums = [0] * 4
    print("  code   same   game   same path")
    for f in (git("ls-files", "games/pokopia") or "").split("\n"):
        if not f.endswith(".ini"):
            continue
        code, game = words(git("show", "HEAD:" + f))
        row = [len(code), len(shared(code, old_code, 4)),
               len(game), len(shared(game, old_game, 1))]
        sums = [a + b for a, b in zip(sums, row)]
        if any(row):
            print("%6d %6d %6d %6d %s" % (*row, f))
    print("machine words: %d new, %d of them upstream's; %d changes in the game, %d with upstream's value" % tuple(sums))

def count_fork(folder, files):
    squeeze = lambda t: re.sub(r"\s+", "", t)
    known, there = [], subprocess.run(["git", "-C", folder, "archive", "main"], capture_output=True, check=True).stdout
    import io, tarfile
    with tarfile.open(fileobj=io.BytesIO(there)) as tar:
        for m in tar:
            if m.isfile() and KINDS.search(m.name):
                known.append([squeeze(t) for t in tar.extractfile(m).read().decode("utf-8", "replace").splitlines() if long(t)])
    known, lines = runs_of(known, 3), 0
    for f in files:
        now = (git("show", "HEAD:" + f) or "").splitlines()
        rows = [(n, t) for n, t in enumerate(now) if long(t)]
        hit = shared([squeeze(t) for _, t in rows], known, 3)
        lines += len(hit)
        if hit:
            print("%6d %6d %s" % (len(hit), len(now), f))
            for k in sorted(hit) if verbose else ():
                print("         %d: %s" % (rows[k][0] + 1, rows[k][1].strip()[:100]))
    print("lines in pieces of 3 or more that the other repository has too: %d" % lines)

args = sys.argv[1:]
verbose, blocks, plain = "-v" in args, "-b" in args, "-n" in args
if "-w" in args:
    count_words()
    sys.exit()
fork = args.pop(args.index("-f") + 1) if "-f" in args[:-1] else None
where = [a for a in args if a not in ("-v", "-b", "-f", "-n")]
files = [f for f in (git("ls-files", "--", *where) or "").split("\n")
         if KINDS.search(f) and (ADDED.match(f) or not f.startswith(OTHERS))]
if fork:
    count_fork(fork, files)
    sys.exit()
upstream = total = in_blocks = 0
kinds = dict.fromkeys("whcdsf", 0)
# A part is counted with the file that includes it.
owner = lambda f: re.sub(r"/(\w+)/\w+\.c$", r"/\1.c", f)
tracked = set((git("ls-files") or "").split("\n"))
units = list(dict.fromkeys(owner(f) if owner(f) in tracked else f for f in files))
with concurrent.futures.ThreadPoolExecutor(3) as pool:
    for path, size, found, runs in (row for rows in pool.map(count, units) for row in rows):
        if path not in files and not any(path.startswith(f[:-2] + "/") for f in files if f.endswith(".c")):
            continue
        n = sum(r[2] for r in runs)
        for letter, line, text in found if plain else ():
            print("%s:%d:%s:%s" % (path, line, letter, text))
        if found and (n or not blocks) and not plain:
            print("%6d %6d %6d %s" % (len(found), n, size, path))
            for letter, _, text in found if verbose else ():
                print("       %s | %s" % (letter, text))
            for first, last, _, text in runs if blocks else ():
                print("         %d-%d: %s" % (first, last, text.strip()[:90]))
        upstream += len(found)
        for letter, _, _ in found:
            kinds[letter] += 1
        in_blocks += n
        total += size
if plain:
    sys.exit()
print("upstream lines: %d of %d, %d of them in pieces of 3 or more" % (upstream, total, in_blocks))
print("to rewrite: %d (work %d, heads %d, comments %d); declarations in headers %d; settings and documents %d; fixed %d" % (
    sum(kinds[k] for k in "whc"), *(kinds[k] for k in "whcdsf")))
PY
