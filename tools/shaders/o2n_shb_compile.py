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

from o2n_shb_files import parsed, read_glsl, slurp
from o2n_shb_progress import TimeLeft
from o2n_shb_store import MODULE, RESULT
from o2n_shb_tools import UamChanges, save_learned

UAM_STAGE = {"vs": "vert", "ps": "frag", "cs": "comp", "gs": "geom", "hs": "tess_ctrl",
             "ds": "tess_eval"}
PRECISE = re.compile(r"\bprecise\s+")


def compile_memory(size):
    """What a compile of `size` bytes of GLSL is booked at. Most need 14 MiB;
    the largest of 260 measured needed 948 MiB for 2 MB, 475 bytes a byte."""
    return 500 * size + 32 * 1024 * 1024


def compile_cost(size):
    """uam's running time for that source, in relative units, for the time
    left: it grows faster than the size, and each start costs something."""
    return (size / 1e4) ** 1.6 + 2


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
        self.env.setdefault("UAM_RA_RETRIES", "16")
        fixed_layout = sys.platform.startswith("linux") and shutil.which("setarch")
        self.prefix = ["setarch", "-R"] if fixed_layout else []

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
            return -1, "error: uam timeout after %d s" % self.opts.timeout
        # Line ends as text mode reads them.
        said = (done.stderr + done.stdout).decode("utf-8", "replace")
        return done.returncode, said.replace("\r\n", "\n").strip()

    def compile(self, job):
        return self.reused(job) or self.fresh(job)

    def reused(self, job):
        """The saved result if it still stands, else None. It stands for the
        same source and register cap, with its module present, made by this
        uam or by one whose successors leave the shader alone."""
        key = job["key"]
        memo = parsed(self.opts.store.get(key, RESULT))
        if not isinstance(memo, dict):
            return None
        data = read_glsl(self.opts, key)
        digest = source_hash(data)
        if (memo.get("glsl") != digest or "rc" not in memo or
                memo.get("maxreg", 0) != self.opts.maxregs.get(key, 0)):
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
        module = self.path(key + ".dksh")
        cap = self.opts.maxregs.get(key, 0)
        with self.unpacked(key + ".glsl", data) as src:
            started = time.time()
            status, error = self.run(job["stage"], module, src, cap)
            note = ""
            # Windows reports a crash as a huge unsigned status.
            if status < 0 or (os.name == "nt" and status >= 0x80000000):
                again, error, note = self.without_precise(job, data, module, cap, error)
                if again is not None:
                    status = again
            made = slurp(module) if status == 0 and os.path.exists(module) else b""
            with contextlib.suppress(OSError):
                os.unlink(module)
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
