# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The first step of a shader pack: collects every NVN2 shader of a Switch 2
dump.

usage: o2n_shextract.py [-j N] [--nro <file>]... <exefs dir> <romfs dir> <out dir>

-j N is how many files are read at once. --nro names a module the game loads;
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
import concurrent.futures as cf
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from shaderfind import files  # noqa: E402
from shaderfind.nvn2 import GRAPHICS, STAGES  # noqa: E402

MODULE_DIR = "modules"  # include/o2n/config.h O2N_MODULE_DIR
WINDOWS_WORKERS = 61    # the most a process pool takes there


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
    workers, modules = os.cpu_count() or 4, []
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
    if os.name == "nt":
        workers = min(workers, WINDOWS_WORKERS)
    return workers, modules, args


def _main_of(exefs):
    path = os.path.join(exefs, "main")
    if os.path.isfile(path):
        return path
    sys.exit("o2n_shextract: no main in %s" % exefs)


def _empty_parts(out):
    """Makes <out>/parts, without the parts of an earlier run."""
    folder = os.path.join(out, "parts")
    os.makedirs(folder, exist_ok=True)
    for name in os.listdir(folder):
        os.unlink(os.path.join(folder, name))


def _run(jobs, workers, out, skipped):
    """{label: (part, shaders)} and the programs, from a pool of workers."""
    results, programs = {}, set()
    with cf.ProcessPoolExecutor(workers) as pool:
        pending = [pool.submit(files.run_job, (number, path, label, portion, out))
                   for number, (path, label, portion, _) in enumerate(jobs)]
        for count, future in enumerate(cf.as_completed(pending), 1):
            try:
                label, part, shaders, passed_over, found = future.result()
            except RuntimeError as e:
                pool.shutdown(wait=False, cancel_futures=True)
                sys.exit("o2n_shextract: %s" % e)
            results[label] = part, shaders
            skipped.update(passed_over)
            programs |= found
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
                conflicts.append("%s: stage %s at %s, %s at %s" % (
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
        lines.append("one key with two stages (kept the first):")
        lines += ["  " + conflict for conflict in conflicts[:50]]
    return lines


def main():
    workers, modules, (exefs, romfs, out) = _arguments(sys.argv[1:])
    skipped = collections.Counter()
    main_nso = _main_of(exefs)
    modules += saved_modules(exefs, modules)
    jobs = files.plan(main_nso, modules, romfs, workers, skipped)
    _empty_parts(out)
    results, programs = _run(jobs, workers, out, skipped)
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
