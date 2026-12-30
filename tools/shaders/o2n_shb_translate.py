# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Running the translator over jobs in batches, and remembering how far a
pass with a new translator got, so a stopped build takes it up there."""
import concurrent.futures as cf
import contextlib
import json
import os
import shutil

from o2n_shb_files import die, pack_glsl
from o2n_shb_jobs import place_inputs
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


def run_translator(opts, number, share, folder):
    """One translator process over `share`, whose shaders come as one file;
    ({key: (message, where)} of those it gave up on, the file, what it said
    last)."""
    listing, made = (os.path.join(folder, "%d.%s" % (number, end)) for end in ("json", "out"))
    with open(listing, "w", encoding="utf-8", newline="\n") as out:
        json.dump(share, out)
    argv = xlate_argv(opts.xlate) + ["glsl", listing, made]
    if opts.host:
        argv.append(opts.host)
    done = opts.guard.run(argv)
    said = done.stderr.decode("utf-8", "replace")
    failed = {}
    for text in said.splitlines():
        cells = text.split("\t") + ["", "", "", "", ""]
        if text.startswith("FAIL\t"):
            failed[cells[1]] = (cells[3], cells[4])
    return failed, made, said.strip()[-500:] or "exit %d" % done.returncode


def read_made(path):
    """(key, GLSL, note) of each shader in a translator's file. Before each is
    a line "<key> <size of the GLSL> <size of the note>". A translator that
    crashed leaves the last one unfinished; it does not count."""
    if not os.path.exists(path):
        return
    with open(path, "rb") as stream:
        while True:
            line = stream.readline()
            cells = line.split()
            if len(cells) != 3 or not line.endswith(b"\n"):
                return
            glsl, note = (stream.read(int(size)) for size in cells[1:])
            if len(note) != int(cells[2]):
                return
            yield cells[0].decode(), glsl, note


def translate_batch(opts, batch, fails):
    """One process a share. One that dies takes the shaders after that point
    with it: they go again in halves, until only the one is left at which the
    translator stops. That one failed."""
    folder = os.path.join(opts.work, "tmp", "xlate")
    os.makedirs(folder, exist_ok=True)
    placed = place_inputs(opts, batch)
    count = min(opts.j, len(batch))
    for job in batch:
        fails.pop(job["key"], None)

    def keep(result):
        """The keys that the process of this result is through with."""
        failed, made, _said = result
        done = set(failed)
        for key, glsl, note in read_made(made):
            opts.store.put(key, {GLSL: pack_glsl(glsl), NOTE: note})
            done.add(key)
        return done

    shares = dict(enumerate(placed[number::count] for number in range(count)))
    works, tries, number = False, 0, count
    while shares:
        results = list(opts.guard.each(
            shares, lambda _number: MEMORY,
            lambda mine: run_translator(opts, mine, shares[mine], folder)))
        with cf.ThreadPoolExecutor(opts.j) as pool:
            through = list(pool.map(keep, [result for _mine, result in results]))
        again, stopped = [], ""
        for (mine, (failed, _made, said)), done in zip(results, through):
            fails.update(failed)
            works = works or bool(done)
            left = [job for job in shares[mine] if job["key"] not in done]
            if not left:
                continue
            stopped = said
            if len(shares[mine]) == 1:
                fails[left[0]["key"]] = ("the translator stopped: " + said.splitlines()[-1], "")
            else:
                again += filter(None, (left[::2], left[1::2]))
        tries += 1
        # It did nothing at all: the translator is broken, not a shader.
        if not works and (tries > 1 or not again):
            die("the translator failed: %s" % stopped)
        if again:
            print("o2n_shbuild: the translator stopped (%s); %d shader(s) go again" % (
                stopped.splitlines()[-1], sum(map(len, again))), flush=True)
        shares = dict(enumerate(again, number))
        number += len(again)
    shutil.rmtree(folder)
    # On the drive before anything says that these are done.
    opts.store.flush()
    save_fails(opts, fails)


def translate(opts, jobs, fails, log=False, before=0):
    """Translates the jobs, J processes to a batch, whose GLSL goes to the
    store when the batch is done. `fails` gains the keys
    that did not translate and loses those that now did. With `log` the
    finished keys go into the folder's record of the pass. `before` were done
    by an earlier run: the count goes on from there."""
    total = len(jobs)
    size = BATCH * opts.j
    # Batches cost much the same, so the estimate counts shaders.
    clock = TimeLeft([1] * total, after=0)
    if before and total > size:
        print("o2n_shbuild: %stranslated %d of %d" % (opts.label, before, before + total),
              flush=True)
    for start in range(0, total, size):
        batch = jobs[start:start + size]
        translate_batch(opts, batch, fails)
        keys = [job["key"] for job in batch]
        if log:
            with open(os.path.join(opts.work, DONE_NAME), "a") as out:
                out.writelines(key + "\n" for key in keys)
        clock.done(len(batch))
        if total > size:
            print("o2n_shbuild: %stranslated %d of %d%s" % (
                opts.label, before + start + len(batch), before + total, clock.text()), flush=True)
