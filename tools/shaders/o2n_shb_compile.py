# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Compiling GLSL with uam under the guard (tools/host/o2n_guard.py), with the
saved result of each compile, and each distinct source compiled once."""
import collections
import concurrent.futures as cf
import contextlib
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time

import o2n_shb_opts  # noqa: F401 (makes tools/host known)
from o2n_shpack import valid_dksh
from o2n_shb_files import parsed, read_glsl, slurp
from o2n_shb_progress import TimeLeft
from o2n_shb_store import MODULE, RESULT
from o2n_shb_tools import UamChanges, save_learned
from o2n_shb_uam import OpenUams

UAM_STAGE = {"vs": "vert", "ps": "frag", "cs": "comp", "gs": "geom", "hs": "tess_ctrl",
             "ds": "tess_eval"}
# Failures of the PC at that moment, not of the shader: the next build tries again.
TIMED_OUT = "error: uam timeout after"
NOT_WRITTEN = "error: the module could not be written whole"
PRECISE = re.compile(r"\bprecise\s+")


def compile_memory(size):
    """What a compile of `size` bytes of GLSL is booked at: what the shader
    needs (the largest of 260 measured needed 948 MiB for 2 MB, 475 bytes a
    byte) and what a uam that stays open keeps of the ones before."""
    return 500 * size + 128 * 1024 * 1024


def compile_cost(size):
    """uam's running time for that source, in relative units, for the time
    left: it grows faster than the size, and each start costs something."""
    return (size / 1e4) ** 1.6 + 2


def as_text(said):
    """uam's messages, with the line ends as text mode reads them."""
    return said.decode("utf-8", "replace").replace("\r\n", "\n").strip()


def source_hash(data):
    return hashlib.sha1(data).hexdigest()


class Compiler:
    """uam as one build runs it. compile() answers for a job with
    (key, exit status, error text, seconds, note)."""

    def __init__(self, opts):
        self.opts = opts
        self.uam_hash = opts.tools["uam"]
        self.uam_id = opts.tools.get("uam_id", "")
        self.changes = UamChanges(opts.uam, self.uam_id, known=opts.tools.get("uam_ids"))
        # Results of an older uam taken as they are.
        self.kept = 0
        self.kept_lock = threading.Lock()
        self.env = dict(os.environ)
        # Rounds in which uam may spill registers and try again, where its own limit is 3.
        # It stops at the first that works: only shaders that would fail need the others.
        self.env.setdefault("UAM_RA_RETRIES", "16")
        fixed_layout = sys.platform.startswith("linux") and shutil.which("setarch")
        self.prefix = ["setarch", "-R"] if fixed_layout else []
        self.open = OpenUams(opts.guard, self.prefix + [opts.uam], self.env, opts.timeout)

    def path(self, name):
        return os.path.join(self.opts.work, "tmp", name)

    def run(self, stage, dst, src, cap=0):
        """(status, output). A negative status is a signal or a timeout. A
        nonzero cap limits uam's registers."""
        env = dict(self.env, O2N_UAM_MAXREG=str(cap)) if cap else self.env
        argv = self.prefix + [self.opts.uam, "-s", UAM_STAGE[stage], "-o", dst, src]
        try:
            done = self.opts.guard.run(argv, timeout=self.opts.timeout, env=env)
        except subprocess.TimeoutExpired:
            return -1, "%s %d s" % (TIMED_OUT, self.opts.timeout)
        return done.returncode, as_text(done.stderr + done.stdout)

    def compile(self, job):
        return self.reused(job) or self.fresh(job)

    def reused(self, job):
        """The saved result if it still stands, else None. It stands for the
        same source and register cap, with its module present, made by this
        uam or by one whose successors leave the shader alone. A failure of
        that moment does not stand."""
        key = job["key"]
        memo = parsed(self.opts.store.get(key, RESULT))
        if not isinstance(memo, dict):
            return None
        data = read_glsl(self.opts, key)
        digest = source_hash(data)
        if (memo.get("glsl") != digest or "rc" not in memo or
                memo.get("maxreg", 0) != self.opts.maxregs.get(key, 0)):
            return None
        if memo["rc"] and any(why in memo.get("err", "") for why in (TIMED_OUT, NOT_WRITTEN)):
            return None
        if memo["rc"] == 0 and not self.opts.store.has(key, MODULE):
            return None
        if memo.get("uam") != self.uam_hash:
            if not self.changes.keeps(memo, data, self.opts.store.get(key, MODULE)):
                return None
            with self.kept_lock:
                self.kept += 1
        return (key, memo["rc"], memo.get("err", ""), memo.get("secs", 0),
                memo.get("note", ""))

    @contextlib.contextmanager
    def unpacked(self, name, data):
        """data as a file in tmp/ for as long as uam needs it."""
        path = self.path(name)
        with open(path, "wb") as out:
            out.write(data)
        try:
            yield path
        finally:
            os.unlink(path)

    def without_precise(self, job, data, module, cap, error):
        """The second try after a crash or timeout: 'precise' taken out, which
        only frees uam to fuse and reorder float operations. Returns the
        status, error text and note to record."""
        text = PRECISE.sub("", data.decode(errors="replace"))
        # Line ends as the translator wrote them, on every system.
        with self.unpacked(job["key"] + ".np.glsl", text.encode("utf-8")) as src:
            status, second = self.run(job["stage"], module, src, cap)
        if status != 0:
            return None, error + "; without precise: " + second[:300], ""
        last = error.splitlines()[-1] if error.strip() else "no message"
        return 0, error, "compiled without 'precise' (%s)" % last[:120]

    def fresh(self, job):
        """Runs uam and saves what came of it."""
        key = job["key"]
        data = read_glsl(self.opts, key)
        cap = self.opts.maxregs.get(key, 0)
        started = time.time()
        status, error, note, made = self.in_open(job, data, cap) or self.alone(job, data, cap)
        memo = {"glsl": source_hash(data), "uam": self.uam_hash, "rc": status,
                "err": error[:2000], "secs": round(time.time() - started, 2), "note": note}
        if self.uam_id:
            memo["uam_id"] = self.uam_id
        if cap:
            memo["maxreg"] = cap
        result = {RESULT: json.dumps(memo).encode()}
        if made:
            self.opts.store.put(key, {MODULE: made, **result})
        else:
            self.opts.store.put(key, result, drop=(MODULE,))
        return key, status, memo["err"], memo["secs"], note

    def in_open(self, job, data, cap):
        """The good result of a uam that stays open, else None. A register cap
        goes by the environment, so such a shader has its own uam."""
        try:
            answer = None if cap else self.open.compile(UAM_STAGE[job["stage"]], data)
        except subprocess.TimeoutExpired:
            return None
        return answer and (0, as_text(answer[0]), "", answer[1])

    def alone(self, job, data, cap):
        """(status, error, note, module) of a uam started for this shader."""
        key = job["key"]
        module = self.path(key + ".dksh")
        note = ""
        with self.unpacked(key + ".glsl", data) as src:
            status, error = self.run(job["stage"], module, src, cap)
            # Windows reports a crash as a huge unsigned status.
            if status < 0 or (os.name == "nt" and status >= 0x80000000):
                again, error, note = self.without_precise(job, data, module, cap, error)
                if again is not None:
                    status = again
            made = slurp(module) if status == 0 and os.path.exists(module) else b""
            with contextlib.suppress(OSError):
                os.unlink(module)
        # uam does not tell that a file of its own came out short: the drive was full.
        if status == 0 and (not made or made[:4] == b"DKSH" and not valid_dksh(made)):
            status, error, note, made = 1, NOT_WRITTEN, "", b""
        return status, error, note, made


def compile_all(opts, comp, todo):
    """Fills comp[key] = (status, error, seconds, note) for every job of todo.
    Jobs with equal GLSL and register cap share one compile and a copy of its
    module; the largest sources start first."""
    compiler = Compiler(opts)
    os.makedirs(os.path.join(opts.work, "tmp"), exist_ok=True)
    same, size = collections.defaultdict(list), {}
    for job in todo:
        data = read_glsl(opts, job["key"])
        size[job["key"]] = len(data)
        same[source_hash(data), opts.maxregs.get(job["key"], 0)].append(job)
    firsts = [group[0] for group in same.values()]
    firsts.sort(key=lambda j: size[j["key"]], reverse=True)
    total = len(firsts)
    head = "o2n_shbuild: %s" % opts.label

    def progress(count, tail=""):
        print("%scompiled %d of %d%s" % (head, count, total, tail), flush=True)

    print("%s%d shaders, %d distinct GLSL sources (compiled once each; earlier "
          "results with the same source and uam are reused)" % (head, len(todo), total),
          flush=True)
    printed = time.monotonic()
    progress(0)
    count = 0
    with cf.ThreadPoolExecutor(opts.j) as pool:
        # Saved results first and reported at once: they cost no time, so
        # the estimate rests on real compiles only.
        missing = []
        for job, result in zip(firsts, pool.map(compiler.reused, firsts)):
            if result is None:
                missing.append(job)
            else:
                comp[result[0]] = result[1:]
                count += 1
    if count:
        progress(count)
    clock = TimeLeft([compile_cost(size[j["key"]]) for j in missing])
    try:
        for _job, (key, *result) in opts.guard.each(
                missing, lambda job: compile_memory(size[job["key"]]), compiler.fresh):
            comp[key] = tuple(result)
            count += 1
            clock.done(compile_cost(size[key]))
            # A line at most every 2 s, and one at the end.
            now = time.monotonic()
            if count == total or now - printed >= 2:
                printed = now
                progress(count, clock.text())
    finally:
        compiler.open.close()

    save_learned(opts, compiler.changes.learned)
    if compiler.kept:
        print("%s%d of %d sources kept from an earlier uam: its changes do not "
              "reach them (tools/shaders/uam/changes.json)" % (head, compiler.kept, total),
              flush=True)
    for first, *others in same.values():
        status, error, _seconds, note = comp[first["key"]]
        made = opts.store.get(first["key"], MODULE) if others and status == 0 else None
        for job in others:
            if made and opts.store.get(job["key"], MODULE) != made:
                opts.store.put(job["key"], {MODULE: made})
            comp[job["key"]] = (status, error, 0.0, note)
    opts.store.flush()
