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
import concurrent.futures as cf
import gzip
import hashlib
import json
import os
import sys
import tempfile
import types

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import o2n_shbuild as sb  # noqa: E402

OUTCOMES = ("kept, same", "picked, differs", "picked, same", "old failed", "missed")


def sources(work):
    """Distinct sources of a work dir by hash: (stage, GLSL, first key)."""
    found = {}
    for folder in (work, os.path.join(work, "b")):
        glsl = os.path.join(folder, "glsl")
        names = sorted(os.listdir(glsl)) if os.path.isdir(glsl) else []
        for name in names:
            key, dot, ending = name.partition(".")
            if ending != "glsl.gz":
                continue
            try:
                with open(os.path.join(glsl, key + ".json")) as stream:
                    stage = json.load(stream)["stage"]
                with open(os.path.join(glsl, name), "rb") as stream:
                    text = gzip.decompress(stream.read())
            except (OSError, ValueError, KeyError):
                continue
            if stage in sb.UAM_STAGE:
                found.setdefault(hashlib.sha1(text).hexdigest(), (stage, text, key))
    return found


def compiler(uam, tmp):
    """The build's compiler for this uam, with no work dir behind it."""
    stamp = {"uam": sb.file_hash([uam]), "uam_id": sb.uam_source_id(uam)}
    return sb.Compiler(types.SimpleNamespace(uam=uam, tools=stamp, work=tmp, maxregs={},
                                             mem=None, timeout=3600))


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
            kept = self.rules.keeps(self.memo, text, outputs[0])
            if before == after:
                return key, "kept, same" if kept else "picked, same"
            return key, "missed" if kept else "picked, differs"
        finally:
            for path in [src] + outputs:
                if os.path.exists(path):
                    os.unlink(path)


def arguments(argv):
    jobs, limit = sb.default_jobs(), 0
    while len(argv) > 1 and argv[0] in ("-j", "--limit"):
        option, value = argv[0], int(argv[1])
        argv = argv[2:]
        if option == "-j":
            jobs = value
        else:
            limit = value
    if len(argv) < 3:
        sys.exit(__doc__)
    return jobs, limit, argv[0], argv[1], argv[2:]


def check_work(pair, work, jobs, limit):
    """Prints a work dir's counts; its number of misses."""
    items = sorted(sources(work).items(), key=lambda entry: len(entry[1][1]))
    items = items[:limit] if limit else items
    with cf.ThreadPoolExecutor(jobs) as pool:
        outcomes = list(pool.map(pair.check, items))
    count = collections.Counter(what for _key, what in outcomes)
    listed = ", ".join("%s %d" % (name, count[name]) for name in OUTCOMES)
    print("%s: %d sources: %s" % (work, len(items), listed), flush=True)
    missed = sorted(key for key, what in outcomes if what == "missed")
    if missed:
        print("  missed (the module differs, the rules keep it): %s" % " ".join(missed[:50]),
              flush=True)
    return len(missed)


def stop_unless_checkable(new_uam, old_uam):
    """The newer compiler, the older binary's hash and version, and the rules
    between them; ends the run where there is nothing to check."""
    newer = compiler(new_uam, None)
    target = newer.uam_id
    if not target:
        sys.exit("%s prints no source id (--o2n-id): build it with "
                 "scripts/build-shader-tools.sh" % new_uam)
    binary = sb.file_hash([old_uam])
    version = newer.changes.id_of(binary, sb.uam_source_id(old_uam))
    if not version:
        sys.exit("%s (binary %s): its version is not known (changes.json binaries, %s.history)"
                 % (old_uam, binary, new_uam))
    between = newer.changes.steps(version)
    if between is None:
        sys.exit("from %s to %s a change has no rule (or a version is not listed): every "
                 "shader is compiled again, nothing to check" % (version, target))
    print("o2n_uamcheck: %s -> %s, %d change(s)" % (version, target, len(between)), flush=True)
    return newer, binary, version


def main():
    jobs, limit, old_uam, new_uam, works = arguments(sys.argv[1:])
    new, old_hash, old_id = stop_unless_checkable(new_uam, old_uam)
    with tempfile.TemporaryDirectory(prefix="o2n-uamcheck-") as tmp:
        pair = Pair(compiler(old_uam, tmp), new, new.changes, old_hash, old_id, tmp)
        missed = sum(check_work(pair, work, jobs, limit) for work in works)
    return 1 if missed else 0


if __name__ == "__main__":
    sys.exit(main())
