#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Counts the lines of upstream Ounce2NX (traumzip, MIT) that are still in the
# tree. Usage: tools/gpl_count.sh [-v] [folder or file ...], default: src include.
# Prints "upstream total path" per file and a sum; -v also prints the lines.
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
          ("src/", "1827c75"), ("include/", "1827c75")]
KINDS = re.compile(r"\.(c|h|cpp|hpp|cc|s|S|py|sh|md)$")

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
    """Indexes of old that a line diff (spaces ignored) leaves in place in new."""
    squeeze = lambda t: re.sub(r"\s+", "", t)
    a, b = [squeeze(t) for t in old], [squeeze(t) for t in new]
    import os, tempfile
    with tempfile.TemporaryDirectory() as d:
        for name, rows in (("a", a), ("b", b)):
            with open(os.path.join(d, name), "w") as f:
                f.write("".join(t + "\n" for t in rows))
        out = subprocess.run(["diff", "--minimal", "--unchanged-line-format=%dn ", "--old-line-format=",
                              "--new-line-format=", os.path.join(d, "a"), os.path.join(d, "b")],
                             capture_output=True, text=True).stdout
    return [int(n) - 1 for n in out.split()]

def count(path):
    now = (git("show", "HEAD:" + path) or "").splitlines()
    rev = next((r for p, r in BEFORE if path.startswith(p)), None)
    old = blame(rev, path) if rev else None
    if old:
        found = [old[i] for i in kept([t for t, _ in old], now)]
    else:
        found = blame("HEAD", path) or []
    return path, len(now), [t for t, up in found if up and len(re.sub(r"[ \t]", "", t)) > 12]

args = sys.argv[1:]
verbose = "-v" in args
where = [a for a in args if a != "-v"] or ["src", "include"]
files = [f for f in (git("ls-files", "--", *where) or "").split("\n") if KINDS.search(f)]
upstream = total = 0
with concurrent.futures.ThreadPoolExecutor(3) as pool:
    for path, lines, found in pool.map(count, files):
        if found:
            print("%6d %6d %s" % (len(found), lines, path))
            if verbose:
                print("\n".join("         | " + t for t in found))
        upstream += len(found)
        total += lines
print("upstream lines: %d of %d" % (upstream, total))
PY
