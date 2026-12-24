# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Running the translator over jobs in batches, and remembering how far a
pass with a new translator got, so a stopped build takes it up there."""
import concurrent.futures as cf
import contextlib
import json
import os
import shutil

from o2n_shb_files import die, pack_glsl, slurp
from o2n_shb_jobs import drop_inputs, write_inputs
from o2n_shb_progress import TimeLeft
from o2n_shb_store import GLSL, NOTE
from o2n_shb_tools import write_tools, xlate_argv

BATCH = 900  # jobs to a translator process in one batch; its first few hundred are the slow ones
MEMORY = 300 << 20  # what one such process is booked at (217 MiB measured)
DONE_NAME = "xlate_done.txt"
FAILS_NAME = "xlate_fails.tsv"


def read_done(work):
    """The unfinished pass of a work folder: (its translator's hash, the keys
    it finished), or (None, nothing)."""
    words = []
    with contextlib.suppress(OSError):
        with open(os.path.join(work, DONE_NAME)) as stream:
            words = stream.read().split()
    if not words:
        return None, set()
    return words[0], set(words[1:])


def translation_plan(work, jobs, xlate, stamped, fails, todo):
    """Picks the jobs to translate. `stamped` is the translator the folder's
    tools.json names; `todo` picks among jobs when it is still `xlate`. A
    translator new to the folder gets every job, less those an earlier,
    stopped pass of its own already did. Returns (jobs, failures that still
    hold, number done before)."""
    done_hash, done = read_done(work)
    if stamped == xlate:
        chosen = [j for j in jobs if todo(j)]
        if done_hash not in (None, xlate):
            # Another translator's half pass overwrote these.
            chosen += [j for j in jobs if j["key"] in done and not todo(j)]
        return chosen, fails, 0
    if done_hash == xlate:
        kept = {key: why for key, why in fails.items() if key in done}
        return [j for j in jobs if j["key"] not in done], kept, len(done)
    with open(os.path.join(work, DONE_NAME), "w") as out:
        out.write(xlate + "\n")
    return list(jobs), {}, 0


def finish_translation(work, tools):
    """All jobs are through: stamp the folder and forget the pass."""
    write_tools(work, tools)
    try:
        os.unlink(os.path.join(work, DONE_NAME))
    except OSError:
        pass


def load_fails(opts):
    """{key: (message, where)} as the last batch left them."""
    fails = {}
    path = os.path.join(opts.work, FAILS_NAME)
    if not os.path.exists(path):
        return fails
    with open(path) as stream:
        for text in stream:
            cells = text.rstrip("\n").split("\t") + ["", ""]
            fails[cells[0]] = (cells[1], cells[2])
    return fails


def save_fails(opts, fails):
    with open(os.path.join(opts.work, FAILS_NAME), "w") as out:
        for key in sorted(fails):
            message, where = (text.replace("\t", " ") for text in fails[key])
            out.write("\t".join((key, message, where)) + "\n")


def run_translator(opts, number, share, out_dir):
    """One translator process over `share`; {key: (message, where)} of those
    it gave up on."""
    listing = os.path.join(opts.work, "xlate.%d.json" % number)
    with open(listing, "w", encoding="utf-8", newline="\n") as out:
        json.dump(share, out)
    argv = xlate_argv(opts.xlate) + ["glsl", listing, out_dir]
    if opts.host:
        argv.append(opts.host)
    try:
        done = opts.guard.run(argv)
    finally:
        os.unlink(listing)
    said = done.stderr.decode("utf-8", "replace")
    failed = {}
    for text in said.splitlines():
        cells = text.split("\t") + ["", "", "", "", ""]
        if text.startswith("FAIL\t"):
            failed[cells[1]] = (cells[3], cells[4])
    # Status 1 says some shaders failed; anything else without a list is fatal.
    if not failed and done.returncode not in (0, 1):
        die("the translator failed: %s" % said.strip()[-500:])
    return failed


def keep(opts, out_dir, key):
    """Takes what the translator wrote for a shader into the store."""
    source, note = (os.path.join(out_dir, key + end) for end in (".glsl", ".json"))
    if os.path.exists(source) and os.path.exists(note):
        opts.store.put(key, {GLSL: pack_glsl(slurp(source)), NOTE: slurp(note)})


def translate_batch(opts, batch, fails):
    out_dir = os.path.join(opts.work, "tmp", "xlate")
    os.makedirs(out_dir, exist_ok=True)
    count = min(opts.j, len(batch))
    results = [failed for _number, failed in opts.guard.each(
        range(count), lambda _number: MEMORY,
        lambda number: run_translator(opts, number, batch[number::count], out_dir))]
    for job in batch:
        fails.pop(job["key"], None)
    for failed in results:
        fails.update(failed)
    with cf.ThreadPoolExecutor(opts.j) as pool:
        for _ in pool.map(lambda job: keep(opts, out_dir, job["key"]),
                          [job for job in batch if job["key"] not in fails]):
            pass
    shutil.rmtree(out_dir)
    # On the drive before anything says that these are done.
    opts.store.flush()
    save_fails(opts, fails)


def translate(opts, jobs, fails, log=False):
    """Translates the jobs, J processes to a batch. Each batch's inputs exist
    only while it runs and its GLSL goes to the store. `fails` gains the keys
    that did not translate and loses those that now did. With `log` the
    finished keys go into the folder's record of the pass."""
    total = len(jobs)
    size = BATCH * opts.j
    # Batches cost much the same, so the estimate counts shaders.
    clock = TimeLeft([1] * total, after=0)
    for start in range(0, total, size):
        batch = jobs[start:start + size]
        write_inputs(opts, batch)
        try:
            translate_batch(opts, batch, fails)
        finally:
            drop_inputs(batch)
        keys = [job["key"] for job in batch]
        if log:
            with open(os.path.join(opts.work, DONE_NAME), "a") as out:
                out.writelines(key + "\n" for key in keys)
        clock.done(len(batch))
        if total > size:
            print("o2n_shbuild: %stranslated %d of %d%s" % (
                opts.label, start + len(batch), total, clock.text()), flush=True)
