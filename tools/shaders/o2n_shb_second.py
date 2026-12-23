# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""--best-of-two: every shader translated once more without one translator
step, in <work>/b, and that module taken where it is the better one."""
import concurrent.futures as cf
import contextlib
import copy
import json
import os
import shutil
import struct

from o2n_shb_compile import compile_all
from o2n_shb_files import put_text, read_glsl, read_json
from o2n_shb_jobs import input_paths
from o2n_shb_opts import HOIST_OFF
from o2n_shb_store import GLSL, MODULE, NOTE, PICK_NAME, RESULT, Store
from o2n_shb_tools import known_uams, tool_hashes
from o2n_shb_translate import finish_translation, load_fails, translate, translation_plan

ONLY_SECOND = "only this version builds"
REASONS = ("less local memory", "more warps", "fewer instructions", ONLY_SECOND)


def warps(gprs):
    """How many warps of a shader with that many registers fit on an SM, as
    uam estimates it."""
    rounded = (max(gprs, 4) + 7) // 8 * 8
    return 4 * min(16, 16384 // (32 * rounded))


def dksh_cost(data):
    """A module's rank, lower is better: local memory per warp, then warps
    (negated), then code bytes."""
    header = struct.unpack_from("<6I", data, 0)
    code_size, program_at = header[3], header[4]
    program = struct.unpack_from("<6I", data, program_at)
    gprs, scratch = program[2], program[5]
    return scratch, -warps(gprs), code_size


def second_opts(opts):
    """The build's settings for <work>/b: its own host file, with the step
    off, and so its own translator stamp."""
    other = copy.copy(opts)
    other.work = os.path.join(opts.work, "b")
    other.label = "second version: "
    os.makedirs(other.work, exist_ok=True)
    other.store = Store(other.work)
    answers = dict(opts.host_answers)
    answers[HOIST_OFF] = False
    other.host = os.path.join(other.work, "host.json")
    if read_json(other.host) != answers:
        put_text(other.host, json.dumps(answers, sort_keys=True))
    other.tools = tool_hashes(other)
    return other


def translate_second(other, jobs, redo):
    """Translates in <work>/b what is missing or in redo; the failures."""
    stamp = read_json(os.path.join(other.work, "tools.json"))
    known_uams(other.tools, stamp)
    stamped = stamp.get("xlate") if isinstance(stamp, dict) else None
    noted = set(other.store.keys(NOTE))
    fails = load_fails(other)

    def missing(job):
        key = job["key"]
        if key in redo:
            return True
        return key not in fails and key not in noted

    chosen, fails, resumed = translation_plan(
        other.work, jobs, other.tools["xlate"], stamped, fails, missing)
    before = " (%d done before a stop)" % resumed if resumed else ""
    print("o2n_shbuild: second version (without the predicated block step): %d to translate%s"
          % (len(chosen), before), flush=True)
    translate(other, chosen, fails, log=stamped != other.tools["xlate"])
    finish_translation(other.work, other.tools)
    return fails


def with_glsl(other, jobs, bfails):
    have = set(other.store.keys(GLSL))
    return [job for job in jobs if job["key"] in have and job["key"] not in bfails]


def drop_equal(opts, other, jobs, fails, bfails):
    """A second GLSL equal to the first is deleted with its module; its note
    stays as the mark that it was translated."""
    def one(job):
        key = job["key"]
        data = read_glsl(other, key)
        if data is None or key in fails or data != read_glsl(opts, key):
            return
        other.store.drop(key, GLSL, MODULE, RESULT)

    present = with_glsl(other, jobs, bfails)
    # All of them are compared: the first version may be the one that changed.
    with cf.ThreadPoolExecutor(opts.j) as pool:
        list(pool.map(one, present))


def judge(opts, other, key, comp, bcomp, fails):
    """Why the second module of key is taken, or None to keep the first."""
    status, _error, _seconds, note = bcomp[key]
    first_built = key not in fails and comp.get(key, (1,))[0] == 0
    # Not taken: one that failed, or needed 'precise' removed where the first
    # version compiled.
    if status != 0 or (note and first_built):
        return None
    first = opts.store.get(key, MODULE)
    if not first_built or not first:
        return ONLY_SECOND
    mine = dksh_cost(first)
    theirs = dksh_cost(other.store.get(key, MODULE))
    for reason, old, new in zip(REASONS, mine, theirs):
        if new != old:
            return reason if new < old else None
    return None


def second_version(opts, jobs, comp, fails, redo):
    """Builds the second version of jobs and lists in b/pick.txt the modules it
    wins with; {key: reason}. `redo` names keys translated anew in this run,
    so their second GLSL is too. A shader that only this version builds
    leaves `fails` and gets its result in `comp`."""
    other = second_opts(opts)
    inputs = os.path.join(other.work, "in")
    shutil.rmtree(inputs, ignore_errors=True)
    bjobs = [input_paths(dict(job), inputs) for job in jobs]
    bfails = translate_second(other, bjobs, redo)
    drop_equal(opts, other, bjobs, fails, bfails)
    differ = with_glsl(other, bjobs, bfails)
    bcomp = {}
    compile_all(other, bcomp, differ)
    picked = {}
    for job in differ:
        key = job["key"]
        reason = judge(opts, other, key, comp, bcomp, fails)
        if reason is None:
            continue
        picked[key] = reason
        if reason == ONLY_SECOND:
            fails.pop(key, None)
            comp[key] = bcomp[key]
    put_text(os.path.join(other.work, PICK_NAME), "".join(key + "\n" for key in sorted(picked)))
    other.store.close()
    opts.second_stats = (len(differ), len(bjobs))
    for name in ("in", "tmp"):
        with contextlib.suppress(OSError):
            os.rmdir(os.path.join(other.work, name))
    return picked
