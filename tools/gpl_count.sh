#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Counts the lines of upstream Ounce2NX (traumzip, MIT) that are still in the
# tree. Usage: tools/gpl_count.sh [-v | -b] [folder or file ...], default: the
# whole project without other people's code. Prints "upstream blocks total path"
# per file and a sum; blocks: how many of the lines stand in pieces of 3 or more.
# -v also prints the lines, -b only those pieces with their line numbers.
#
# Blame at HEAD is not enough: a file put back to its upstream text after a
# rewrite is blamed on the commit that put it back. So each file is compared
# with its text before the rewrite rounds: a line counts when upstream wrote it
# there and it is still in place. Files without such a text use blame at HEAD.
# Lines of 12 characters or fewer are left out (braces and short statements
# match by chance).
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
exec python3 -I - "$@" <<'PY'
import concurrent.futures, re, subprocess, sys

BEFORE = [("src/common/", "9b3df82"), ("src/settings/", "c8f56f5"), ("src/gui/", "c8f56f5"),
          ("src/", "1827c75"), ("include/", "1827c75"), ("", "c000651")]
KINDS = re.compile(r"(\.(c|h|cpp|hpp|cc|s|S|py|sh|md|cs|csproj|cmake|glsl|ini|inc|patch|json|yml|template)|/?Makefile|CMakeLists\.txt)$")
# Other people's code with its own licence, and texts that only name them.
OTHERS = ("third_party/", "assets/", "src/runtime/shaders/ffx")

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
            rows.append((line[1:], "traumzip" in mail))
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

def long(text):
    return len(re.sub(r"[ \t]", "", text)) > 12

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
    now = (git("show", "HEAD:" + path) or "").splitlines()
    rev = next((r for p, r in BEFORE if path.startswith(p)), None)
    old = blame(rev, path) if rev else None
    if old:
        marks = {j: old[i][1] for i, j in kept([t for t, _ in old], now)}
    else:
        marks = {j: up for j, (_, up) in enumerate(blame("HEAD", path) or [])}
    return path, now, [now[j] for j in sorted(marks) if marks[j] and j < len(now) and long(now[j])], pieces(marks, now)

args = sys.argv[1:]
verbose, blocks = "-v" in args, "-b" in args
where = [a for a in args if a not in ("-v", "-b")]
files = [f for f in (git("ls-files", "--", *where) or "").split("\n") if KINDS.search(f) and not f.startswith(OTHERS)]
upstream = total = in_blocks = 0
with concurrent.futures.ThreadPoolExecutor(3) as pool:
    for path, now, found, runs in pool.map(count, files):
        n = sum(r[2] for r in runs)
        if found and (n or not blocks):
            print("%6d %6d %6d %s" % (len(found), n, len(now), path))
            for text in found if verbose else ():
                print("         | " + text)
            for first, last, _ in runs if blocks else ():
                print("         %d-%d: %s" % (first, last, now[first - 1].strip()[:90]))
        upstream += len(found)
        in_blocks += n
        total += len(now)
print("upstream lines: %d of %d, %d of them in pieces of 3 or more" % (upstream, total, in_blocks))
PY
