#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Tests the rules of uam/changes.json on real shaders: every GLSL source of
some work folders is compiled by an older and a newer uam. Where the modules
differ and the rules would still keep the old one, a rule is too narrow (a
"miss"). A rule that picks a source with an unchanged module only wastes
compile time.

usage: python3 -I tools/shaders/o2n_uamcheck.py [-j N] [--limit N]
                              <older uam> <newer uam> <work dir> [...]

A work dir is one of o2n_shbuild.py; its second version (b/) counts too, and
nothing in it is written. --limit takes the N smallest sources of each. The
older uam must be identifiable (--o2n-id, changes.json or the newer one's
.history). Compiles run as in a build, without register caps. Exit status 1
if there is a miss."""
import collections
import contextlib
import gzip
import hashlib
import json
import os
import sys
import tempfile
import types
import zlib

# Isolated Python (-I) does not put a script's folder on the path.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import o2n_shbuild as sb  # noqa: E402
from o2n_shb_store import GLSL, NOTE, Store  # noqa: E402

OUTCOMES = ("kept, same", "picked, differs", "picked, same", "old failed", "missed")


def read_source(store, key):
    """(stage, GLSL) of a shader; None if its entry is damaged, which is for the
    next build to find, or if uam does not compile its stage."""
    with contextlib.suppress(ValueError, LookupError, TypeError, OSError, EOFError, zlib.error):
        stage = json.loads(store.get(key, NOTE) or b"")["stage"]
        text = gzip.decompress(store.get(key, GLSL))
        return (stage, text) if stage in sb.UAM_STAGE else None
    return None


def sources(*folders):
    """Distinct sources of the folders by hash: (stage, GLSL, first key)."""
    found = {}
    for folder in folders:
        with Store(folder) as store:
            for key in store.keys(GLSL):
                stage, text = read_source(store, key) or (None, None)
                if stage:
                    found.setdefault(hashlib.sha1(text).hexdigest(), (stage, text, key))
    return found


def compiler(uam, tmp, guard):
    """The build's compiler for this uam, with no work dir behind it."""
    stamp = {"uam": sb.file_hash([uam]), "uam_id": sb.uam_source_id(uam)}
    return sb.Compiler(types.SimpleNamespace(uam=uam, tools=stamp, work=tmp, maxregs={},
                                             timeout=3600, guard=guard))


class Pair:
    """Both compilers and the question the rules answer for one source."""

    def __init__(self, old, new, rules, old_hash, old_id, tmp):
        self.compilers = (("old", old), ("new", new))
        self.rules = rules
        self.memo = {"rc": 0, "uam": old_hash, "uam_id": old_id}
        self.tmp = tmp

    def check(self, item):
        """(key, outcome) of one source."""
        digest, (stage, text, key) = item
        src = os.path.join(self.tmp, digest + ".glsl")
        outputs = [os.path.join(self.tmp, "%s.%s.dksh" % (digest, tag))
                   for tag, _ in self.compilers]
        with open(src, "wb") as out:
            out.write(text)
        try:
            modules = []
            for (_tag, uam), dst in zip(self.compilers, outputs):
                module = None
                if uam.run(stage, dst, src)[0] == 0:
                    with open(dst, "rb") as stream:
                        module = stream.read()
                modules.append(module)
            before, after = modules
            if before is None:
                return key, "old failed"
            kept = self.rules.keeps(self.memo, text, before)
            if before == after:
                return key, "kept, same" if kept else "picked, same"
            return key, "missed" if kept else "picked, differs"
        finally:
            for path in [src] + outputs:
                if os.path.exists(path):
                    os.unlink(path)


def arguments(argv):
    """(processes at once, sources of each folder or 0 for all, older uam,
    newer uam, folders)"""
    options = {"-j": sb.default_jobs(), "--limit": 0}
    while len(argv) > 1 and argv[0] in options:
        options[argv[0]] = int(argv[1])
        argv = argv[2:]
    if len(argv) < 3:
        sys.exit(__doc__)
    return (*options.values(), argv[0], argv[1], argv[2:])


def check_work(pair, work, guard, limit):
    """Prints a work dir's counts; its number of misses."""
    found = sources(work, os.path.join(work, "b"))
    items = sorted(found.items(), key=lambda entry: len(entry[1][1]))
    items = items[:limit] if limit else items
    outcomes = [outcome for _item, outcome in guard.each(
        items, lambda item: sb.compile_memory(len(item[1][1])), pair.check)]
    count = collections.Counter(what for _key, what in outcomes)
    listed = ", ".join("%s %d" % (name, count[name]) for name in OUTCOMES)
    print("%s: %d sources: %s" % (work, len(items), listed), flush=True)
    missed = sorted(key for key, what in outcomes if what == "missed")
    if missed:
        print("  missed (the module differs, the rules keep it): %s" % " ".join(missed[:50]),
              flush=True)
    return len(missed)


def stop_unless_checkable(new_uam, old_uam, tmp, guard):
    """The newer compiler and the older binary's hash and version; ends the run
    with the reason where the rules between the two cannot be checked."""
    newer = compiler(new_uam, tmp, guard)
    binary = sb.file_hash([old_uam])
    version = newer.changes.id_of(binary, sb.uam_source_id(old_uam))
    between = newer.changes.steps(version)
    if between is not None:
        print("o2n_uamcheck: %s -> %s, %d change(s)" % (version, newer.uam_id, len(between)),
              flush=True)
        return newer, binary, version
    if not newer.uam_id:
        why = "%s prints no source id (--o2n-id): build it with scripts/build-shader-tools.sh" % (
            new_uam)
    elif not version:
        why = "%s (binary %s): its version is not known (changes.json binaries, %s.history)" % (
            old_uam, binary, new_uam)
    else:
        why = ("from %s to %s a change has no rule (or a version is not listed): every shader is "
               "compiled again, nothing to check" % (version, newer.uam_id))
    sys.exit(why)


def main():
    jobs, limit, old_uam, new_uam, works = arguments(sys.argv[1:])
    sb.step_back()
    with tempfile.TemporaryDirectory(prefix="o2n-uamcheck-") as tmp:
        guard = sb.Guard(jobs, folder=tmp)
        new, old_hash, old_id = stop_unless_checkable(new_uam, old_uam, tmp, guard)
        pair = Pair(compiler(old_uam, tmp, guard), new, new.changes, old_hash, old_id, tmp)
        missed = sum(check_work(pair, work, guard, limit) for work in works)
    return 1 if missed else 0


if __name__ == "__main__":
    sys.exit(main())
