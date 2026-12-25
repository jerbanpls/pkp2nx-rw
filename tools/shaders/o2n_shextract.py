# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The first step of a shader pack: collects every NVN2 shader of a Switch 2
dump.

usage: o2n_shextract.py [-j N] [--nro FILE ...] <exefs dir> <romfs dir> <out dir>

-j N is how many files are read at once, at most (tools/host/o2n_guard.py keeps
memory and processor threads free for other programs). --nro names a module the game loads;
every .nro in the modules folder beside <exefs dir> (where scripts/sdftp.py
pull-modules puts what the runtime saved on the console) counts as named.

<out dir> gets:
  parts/<n>.bin  the shaders of one job, each a control section and its code
  shaders.tsv    key, stage, part, offset, control length, code length and
                 where the shader was first seen
  programs.tsv   the keys of the graphics programs of two or more stages that
                 the containers hold ('-': the stage is not there)
  summary.txt    counts per stage and source, and what was left out

Read: main (NSO), the modules (NRO) and every RomFS file, through these
containers: GLSLC outputs, BNSH, zstd, SARC, agl's BAHS and NDSR, sead's
primitive drawer, Koei Tecmo's RDB data, chunked zlib and LINKDATA, Shin'en's
SHN!, Camelot's CRA with NARC (a module must hold its file table), Capcom's
KPKA 4 and Unreal .pak 10 and 11. An archive of the last two whose table
cannot be read is read as plain data. Task, mesh and ray tracing shaders are
counted, not taken; other containers need readers of their own.

The formats are documented in the reader modules (shaderfind/); much of that
knowledge comes from nxnative's shader extractor (MIT, Copyright (c) 2026
seedds, see LICENSE-nxnative.txt). The output is game data: keep it out of
the source tree. Run with external/shader-venv/bin/python3 (make
shader-tools); without the lz4 module LZ4 data is unpacked very slowly.
"""
import collections
import os
import pickle
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(HERE, "..", "host")]
from o2n_guard import GIB, MIB, Guard, NoRoom, default_jobs, step_back  # noqa: E402
from shaderfind import files  # noqa: E402
from shaderfind.nvn2 import GRAPHICS, STAGES  # noqa: E402

MODULE_DIR = "modules"  # as in scripts/sdftp_common.py
BUNDLE = 32 * MIB       # small files are read by one process up to this size together,
BUNDLE_FILES = 200      # or this number
READ = "--read"         # how this program starts itself for a bundle


def _say(text):
    print("o2n_shextract: " + text, flush=True)


def saved_modules(beside, given):
    """The .nro files in the modules folder next to a dump's exefs or romfs
    folder, but for those already in given. tools/host/o2n_movies.py uses this
    too."""
    folder = os.path.join(os.path.dirname(os.path.normpath(beside)), MODULE_DIR)
    if not os.path.isdir(folder):
        return []
    named = {os.path.realpath(path) for path in given}
    paths = [os.path.join(folder, name) for name in sorted(os.listdir(folder))
             if name.endswith(".nro")]
    saved = [path for path in paths if os.path.realpath(path) not in named]
    if saved:
        _say("%d module(s) from %s" % (len(saved), folder))
    return saved


def _arguments(args):
    """(workers, modules, [exefs, romfs, out]); leaves with a message."""
    workers, modules = default_jobs(), []
    while len(args) > 1 and args[0] in ("-j", "--nro"):
        option, value, args = args[0], args[1], args[2:]
        if option == "--nro":
            modules.append(value)
            continue
        try:
            workers = int(value)
        except ValueError:
            workers = 0
        if workers < 1:
            sys.exit("o2n_shextract: -j must be a positive integer")
    if len(args) != 3:
        sys.exit(__doc__)
    return workers, modules, args


def _main_of(exefs):
    path = os.path.join(exefs, "main")
    if os.path.isfile(path):
        return path
    sys.exit("o2n_shextract: %s has no main. Give the exefs folder of the dump" % exefs)


def _empty_parts(out):
    """Makes <out>/parts, without the parts of an earlier run."""
    folder = os.path.join(out, "parts")
    os.makedirs(folder, exist_ok=True)
    for name in os.listdir(folder):
        os.unlink(os.path.join(folder, name))


def _bundles(jobs, out):
    """The jobs, largest first, in lists that one process each reads."""
    bundles, size = [], 0
    for number, (path, label, portion, length) in enumerate(jobs):
        if not bundles or size + length > BUNDLE or len(bundles[-1][1]) >= BUNDLE_FILES:
            bundles.append([0, []])
            size = 0
        size += length
        bundles[-1][0] = size
        bundles[-1][1].append((number, path, label, portion, out))
    return bundles


def _memory_for(bundle):
    """What reading it is booked at: large files are mapped, not loaded, but
    compressed ones are unpacked in memory."""
    return 128 * MIB + min(2 * bundle[0], GIB)


def read_bundle(path):
    """In a process of its own: the jobs listed in the file at path; what
    came of them replaces the list."""
    with open(path, "rb") as f:
        jobs = pickle.load(f)
    try:
        results = [files.run_job(job) for job in jobs]
    except RuntimeError as e:
        sys.exit(str(e))
    with open(path, "wb") as f:
        pickle.dump(results, f)


def _run(jobs, workers, out, skipped):
    """{label: (part, shaders)} and the programs."""
    results, programs, count = {}, set(), 0
    guard = Guard(workers, folder=out, say=_say)

    def read(bundle):
        path = os.path.join(out, "parts", "jobs.%d" % bundle[1][0][0])
        with open(path, "wb") as f:
            pickle.dump(bundle[1], f)
        try:
            done = guard.run([sys.executable, "-I", os.path.abspath(__file__), READ, path])
            if done.returncode:
                sys.exit("o2n_shextract: " + done.stderr.decode("utf-8", "replace").strip()[-600:])
            with open(path, "rb") as f:
                return done.stderr, pickle.load(f)
        finally:
            os.unlink(path)

    for _bundle, (said, answers) in guard.each(_bundles(jobs, out), _memory_for, read):
        sys.stderr.write(said.decode("utf-8", "replace"))
        for label, part, shaders, passed_over, found in answers:
            results[label] = part, shaders
            skipped.update(passed_over)
            programs |= found
            count += 1
            _say("%d/%d files, %s: %d shader(s)" % (count, len(jobs), label, len(shaders)))
    return results, programs


def _merge(jobs, results):
    """One entry per key, the first in job order; shaders per source; and the
    keys seen with two stages."""
    kept, sources, conflicts = {}, collections.Counter(), []
    for job in jobs:
        label = job[1]
        part, shaders = results[label]
        for key, (stage, offset, control, code, where) in shaders.items():
            if key not in kept:
                kept[key] = stage, part, offset, control, code, where
                sources[label.split("[", 1)[0]] += 1
            elif kept[key][0] != stage:
                conflicts.append("%s: %s in %s, but %s in %s" % (
                    key, kept[key][0], kept[key][5], stage, where))
    return kept, sources, conflicts


def _write(out, name, lines):
    with open(os.path.join(out, name), "w", encoding="utf-8", newline="\n") as f:
        for line in lines:
            f.write(line + "\n")


def _summary(kept, programs, sources, skipped, conflicts):
    stages = collections.Counter(entry[0] for entry in kept.values())
    per_stage = ", ".join("%s %d" % (s, stages[s]) for s in STAGES if stages[s])
    lines = ["shaders: %d (%s)" % (len(kept), per_stage),
             "graphics programs of two or more stages in the containers: %d" % len(programs),
             "by source (where each key was first found):"]
    lines += ["  %7d %s" % (count, label) for label, count in sources.most_common()]
    if skipped:
        lines.append("skipped:")
        lines += ["  %7d %s" % (count, why) for why, count in skipped.most_common()]
    if conflicts:
        lines.append("keys found as two different stages (the first is kept): %d" % len(conflicts))
        lines += ["  " + conflict for conflict in conflicts[:50]]
    return lines


def main():
    if len(sys.argv) == 3 and sys.argv[1] == READ:
        read_bundle(sys.argv[2])
        return
    workers, modules, (exefs, romfs, out) = _arguments(sys.argv[1:])
    step_back()
    skipped = collections.Counter()
    main_nso = _main_of(exefs)
    modules += saved_modules(exefs, modules)
    jobs = files.plan(main_nso, modules, romfs, workers, skipped)
    _empty_parts(out)
    try:
        results, programs = _run(jobs, workers, out, skipped)
    except NoRoom as why:
        sys.exit("o2n_shextract: %s" % why)
    kept, sources, conflicts = _merge(jobs, results)
    _write(out, "shaders.tsv", ["key\tstage\tpart\toffset\tcontrol\tcode\tsource"] +
           ["%s\t%s\t%s\t%d\t%d\t%d\t%s" % ((key,) + kept[key]) for key in sorted(kept)])
    _write(out, "programs.tsv", ["\t".join(GRAPHICS)] +
           ["\t".join(program) for program in sorted(programs)])
    summary = _summary(kept, programs, sources, skipped, conflicts)
    _write(out, "summary.txt", summary)
    print("\n".join(summary))


if __name__ == "__main__":
    main()
