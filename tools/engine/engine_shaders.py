# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The shader pack's build, a job that lives on when the front end closes.

shaders starts job-run apart from itself and returns once that holds
<work folder>/job.lock. The job holds the lock for all its life, so "running"
means "the lock is held"; only the holder writes job.json meanwhile."""
import glob
import json
import os
import re
import subprocess
import sys
import time

import engine_core as core
import engine_doctor as doctor
import engine_dumps as dumps
import engine_packs as packs
import engine_profiles as profiles
import engine_tools as tools
import engine_work as work

PACK_WITHOUT_SOME = 3  # o2n_shbuild.py's exit status for a pack that lacks failed shaders
LOG_KEEP = 20 << 20  # a longer job log becomes job.log.1 at the next build
# The dump the job builds from: the one chosen at its start, whatever is
# chosen while it gets going.
JOB_DUMP_ENV = "O2N_JOB_EXEFS"
START_WAIT = 30
# Checks of doctor that a build cannot start without.
BUILD_NEEDS = ("shader_tools", "dotnet", "shader_python")
LOCK_WAIT = 1.0
COMPILE_EARLY = "largest shaders first, so the count starts slowly and speeds up later"
_ALREADY = "The shader pack is being built already."
_ENDED = "The build ended at once."


def _step_pattern(said):
    return re.compile(said + r"(?:, about (\d+) s left)?")


# (line of a tool, task, unit, text). The second version of each shader is
# o2n_shbuild's, without one translator step.
PROGRESS = (
    (re.compile(r"o2n_shextract: (\d+)/(\d+) files"), "extract", "files",
     "Part 1 of 3, looking for shaders"),
    (re.compile(r"o2n_shbuild: carried over (\d+) of (\d+)"), "carry", "shaders",
     "Putting the finished shaders into fewer files (once)"),
    (_step_pattern(r"o2n_shbuild: translated (\d+) of (\d+)"), "translate", "shaders",
     "Part 2 of 3, translating"),
    (_step_pattern(r"o2n_shbuild: compiled (\d+) of (\d+)"), "compile", "sources",
     "Part 3 of 3, compiling"),
    (_step_pattern(r"o2n_shbuild: second version: translated (\d+) of (\d+)"), "translate",
     "shaders", "Part 3 of 3, second version: translating"),
    (_step_pattern(r"o2n_shbuild: second version: compiled (\d+) of (\d+)"), "compile",
     "sources", "Part 3 of 3, second version: compiling"),
    (re.compile(r"o2n_shpack: packed (\d+) of (\d+)"), "pack", "shaders",
     "Writing the shader pack"),
)


def _switched_on(name):
    return os.environ.get(name, "").strip() == "1"


def tool_paths():
    """(extractor, builder, the extractor's Python); the environment may name
    others, for tests."""
    home = core.repo_path("tools", "shaders")

    def chosen(variable, name):
        return os.environ.get(variable) or os.path.join(home, name)

    return (chosen("O2N_SHEXTRACT", "o2n_shextract.py"), chosen("O2N_SHBUILD", "o2n_shbuild.py"),
            tools.shader_python())


def build_options():
    """The front end's build settings as options of o2n_shbuild.py; unset or
    not positive leaves the tool's default."""
    options = []
    jobs = os.environ.get("O2N_SHADER_JOBS", "").strip()
    if jobs.isdigit() and int(jobs) > 0:
        options += ["-j", str(int(jobs))]
    memory = os.environ.get("O2N_SHADER_MEM_GIB", "").strip()
    try:
        positive = bool(memory) and float(memory) > 0
    except ValueError:
        positive = False
    if positive:
        options += ["--mem-gib", memory]
    for variable, option in (("O2N_SHADER_BEST_OF_TWO", "--best-of-two"),
                             ("O2N_SHADER_FIX_PACK", "--fix-pack")):
        if _switched_on(variable):
            options.append(option)
    return options


# --- starting it ------------------------------------------------------------------

def _log_end(log):
    """Where the next line of the job log will start."""
    return os.path.getsize(log) if os.path.isfile(log) else 0


def job_failure_from_log(log, start):
    """What the job said last, from where this run's log begins."""
    try:
        with open(log, "rb") as f:
            f.seek(start)
            lines = f.read().decode("utf-8", "replace").splitlines()
    except OSError:
        return _ENDED
    for line in lines[::-1]:
        try:
            said = json.loads(line)
        except ValueError:
            continue
        if said.get("t") == "error":
            return said.get("text") or _ENDED
    return (lines and lines[-1]) or _ENDED


def _detach(argv, out):
    """Starts argv so that it outlives this process and the front end."""
    how = {"stdin": subprocess.DEVNULL, "stdout": out, "stderr": subprocess.STDOUT,
           "cwd": core.REPO}
    if os.name != "nt":
        return subprocess.Popen(argv, start_new_session=True, **how)
    # DETACHED_PROCESS already means no console; breaking away from the app's
    # job object lets the build go on without the app.
    flags = subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP
    try:
        return subprocess.Popen(argv, creationflags=flags | subprocess.CREATE_BREAKAWAY_FROM_JOB,
                                **how)
    except OSError:  # no breaking away allowed: it then ends with the app
        return subprocess.Popen(argv, creationflags=flags, **how)


def _wait_for_start(folder, job, run_id, log, start):
    """Returns once the job has said it runs, so that a watch started next
    does not see the last build."""
    until = time.time() + START_WAIT
    while (work.read_job_file(folder) or {}).get("id") != run_id:
        if job.poll() is not None:
            raise core.Failure("job_failed", core.redact(job_failure_from_log(log, start)),
                               core.SEE_ACTIVITY)
        if time.time() > until:
            raise core.Failure("job_failed", "The build did not start within %d s." % START_WAIT)
        time.sleep(0.1)


def cmd_shaders(args):
    core.usage(args, 1, "usage: shaders <folder>")
    folder = args[0]
    profiles.profile_dir(folder)
    info = profiles.game_info(folder)
    good, detail = profiles.dump_check(info)
    if not good:
        raise core.Failure("no_dump", detail, "Choose the dump first.")
    if work.job_running(folder, work.job_version(folder)):
        raise core.Failure("running", _ALREADY)
    # The job takes this dump and its version along.
    exefs = info["local"].get("exefs") or ""
    version = None
    if info["several_versions"]:
        version = core.profile_mod().version_for(profiles.profile_dir(folder), exefs)
    work.pin_version(folder, version)
    os.environ[JOB_DUMP_ENV] = exefs
    work.check_output()
    if info["loads_modules"] and not work.have_modules(info):
        raise core.Failure("no_modules", "This game loads code at run time, and some of its "
                           "shaders are in that code.",
                           "Fetch the modules first (the step above).")
    if not os.environ.get("O2N_SHBUILD"):  # a stand-in needs none of them
        doctor.require(BUILD_NEEDS, "Get what is missing under Setup, then build again.")
    home = work.job_dir(folder)
    os.makedirs(home, exist_ok=True)
    free = work.free_bytes(home)
    log = os.path.join(home, work.JOB_LOG)
    if _log_end(log) > LOG_KEEP:
        os.replace(log, log + ".1")
    start = _log_end(log)
    run_id = os.urandom(8).hex()
    argv = core.python_argv(sys.executable, core.ENTRY, "--repo", core.REPO, "job-run",
                            "shaders", folder, run_id)
    with open(log, "ab") as out:
        job = _detach(argv, out)
    _wait_for_start(folder, job, run_id, log, start)
    memory = doctor.total_memory()
    return {"started": True, "dir": home, "free": free,
            "low_space": free is not None and free < work.WORK_FREE,
            "low_memory": bool(memory) and memory < doctor.SHADER_MEMORY}


# --- the job --------------------------------------------------------------------------

def _progress_of(line):
    """What a progress line of a tool says, as core.progress takes it: the
    values and the named ones; None for any other line."""
    for pattern, task, unit, text in PROGRESS:
        found = pattern.search(line)
        if not found:
            continue
        numbers = found.groups()
        more = {}
        if len(numbers) > 2 and numbers[2]:
            secs = int(numbers[2])
            # Another part follows: a translation's compile, or the second
            # version after the first one's.
            followed = task == "translate" or (
                _switched_on("O2N_SHADER_BEST_OF_TWO") and "second version" not in text)
            more = {"eta": secs, "left": core.time_left_text(secs, followed)}
        elif task == "compile":
            # No estimate until 1% is done; the count would look like days.
            more = {"left": COMPILE_EARLY}
        return (task, int(numbers[0]), int(numbers[1]), unit, text), more
    return None


def run_tool(folder, step, argv, good=(0,)):
    """Runs one tool of the build. good: the exit statuses to go on with."""
    work.write_job(folder, step=step)
    words = (os.path.basename(a) if os.path.isabs(a) and a.endswith(".py") else a for a in argv)
    core.say("%s: %s" % (step, " ".join(words)))
    program = core.Running(argv)
    last, shown = "", None
    for line in program:
        last = line
        now = _progress_of(line)
        if now:
            shown = now
            core.progress(*now[0], **now[1])
            continue
        core.say(line)
        pause = core.pause_said(line)
        if shown and pause is not None:
            core.progress(*shown[0], **({"left": pause} if pause else shown[1]))
    if program.code not in good:
        raise core.Failure("tool_failed", core.redact("%s stopped (exit %d): %s" %
                                                      (step, program.code, last)),
                           core.SEE_ACTIVITY)


def summary_skipped(path):
    """[(count, why)] of the "skipped:" lines of the extractor's summary.txt."""
    found = []
    try:
        with open(path) as f:
            listed = False
            for line in f:
                if line.startswith("skipped:"):
                    listed = True
                    continue
                if not listed:
                    continue
                if not line.startswith("  "):
                    break
                count, _, why = line.strip().partition(" ")
                if count.isdigit():
                    found.append((int(count), why))
    except OSError:
        pass
    return found


def _extractor_hash(extractor):
    """The extractor by content: the program and the readers of each engine's
    files, which find the shaders."""
    readers = glob.glob(os.path.join(glob.escape(os.path.dirname(extractor)), "shaderfind", "*.py"))
    return " ".join(str(work.file_hash(path)) for path in [extractor, *sorted(readers)])


def _extraction_kept(info, stamp_file, want):
    """Whether the extraction there is of this dump by this extractor."""
    had = core.read_json(stamp_file)
    summary = os.path.join(os.path.dirname(stamp_file), "summary.txt")
    try:
        kept = (isinstance(had, dict) and had.get("extractor") == want["extractor"] and
                work.same_dump(had.get("dump"), info) and os.path.isfile(summary))
    except (OSError, ValueError):
        return False
    if kept and had != want:  # a record by place: by content from now on
        core.write_json(stamp_file, want)
    return kept


def _extract(folder, info, stamp, extract_dir):
    extractor, _builder, python = tool_paths()
    if not os.path.isfile(python):
        python = sys.executable
    want = {"dump": stamp, "extractor": _extractor_hash(extractor)}
    stamp_file = os.path.join(extract_dir, "stamp.json")
    if _extraction_kept(info, stamp_file, want):
        core.emit("log", level="info",
                  text="extract: kept (the dump and the extractor are the same as last time)")
        return
    if os.path.isfile(stamp_file):
        os.unlink(stamp_file)
    exefs, romfs, _modules = profiles.dump_paths(info)
    run_tool(folder, "extract",
             core.python_argv(python, extractor, exefs, romfs, extract_dir))
    core.write_json(stamp_file, want)


def _shaders_found(extract_dir):
    try:
        with open(os.path.join(extract_dir, "shaders.tsv"), encoding="utf-8") as f:
            return sum(1 for _line in f) - 1  # without the header
    except OSError:
        return 0


def _count_failed(build_dir):
    try:
        with open(os.path.join(build_dir, "failed.txt"), encoding="utf-8") as f:
            return sum(1 for line in f if line.strip())
    except OSError:
        return 0


def _add(folder, info, keys, failed, extract_dir):
    """Builds only the replacements that a good pack lacks, from the shaders
    `keys` they stand in for, into the fix pack beside it. That takes minutes,
    also when the work files of the pack are gone."""
    pack = profiles.local_path(info, "shader_pack")
    fix = os.path.join(os.path.dirname(os.path.abspath(pack)), core.sdftp().PACK_FIX_NAME)
    build_dir = os.path.join(work.job_dir(folder), "build", "added")
    os.makedirs(build_dir, exist_ok=True)
    listed = os.path.join(build_dir, "keys.txt")
    core.replace_text(listed, "".join(key + "\n" for key in keys))
    core.say("The pack stays. %d shader(s) get a replacement of this version." % len(keys))
    _extractor, builder, python = tool_paths()
    if not os.path.isfile(python):
        python = sys.executable
    run_tool(folder, "build", core.python_argv(
        python, builder, "--profile", profiles.profile_dir(folder), "--keys", listed, "--pack", fix,
        *(["--base", fix] if os.path.isfile(fix) else []),
        *(option for option in build_options() if option != "--fix-pack"), extract_dir, build_dir),
        good=(0, PACK_WITHOUT_SOME))
    work.write_job(folder, state="done", step="done", failed=failed, pack=pack, ended=time.time())
    return {"pack": pack, "failed": failed}


def _build(folder, info):
    """Extracts, translates, compiles and packs; returns the job's result."""
    home = work.job_dir(folder)
    stamp = work.dump_stamp(info)
    extract_dir = os.path.join(home, "extract")
    build_dir = os.path.join(home, "build")
    packs.keep_built_uam(folder, build_dir)
    # The output folder as chosen now holds for all of this build.
    pack = work.new_pack(folder)
    os.makedirs(os.path.dirname(pack), exist_ok=True)
    _extract(folder, info, stamp, extract_dir)
    skipped = summary_skipped(os.path.join(extract_dir, "summary.txt"))
    for count, why in skipped:
        core.emit("log", level="warn", text="extract skipped %d: %s" % (count, why))
    work.write_job(folder, skipped=sum(count for count, _why in skipped))
    if _shaders_found(extract_dir) <= 0:
        raise core.Failure("no_shaders", "The extractor found no shaders in the dump.",
                           "Is it a whole dump of this game? Choose or extract it again.")
    good, _detail, failed = packs.pack_state(info, folder)
    alone = packs.shaders_to_add(info, folder, good)
    if alone:
        return _add(folder, info, alone, failed, extract_dir)
    _extractor, builder, python = tool_paths()
    if not os.path.isfile(python):  # without its zstd the pack comes out plain
        python = sys.executable
    run_tool(folder, "build", core.python_argv(
        python, builder, "--profile", profiles.profile_dir(folder), "--pack", pack,
        *build_options(), extract_dir, build_dir), good=(0, PACK_WITHOUT_SOME))
    failed = _count_failed(build_dir)
    dumps.choose_pack(folder, "shader_pack", pack)
    ended = time.time()
    built = {"pack": pack, "stamp": stamp, "failed": failed, "ended": ended}
    uam, uam_id = packs.read_tools_stamp(build_dir)  # the uam that built it
    for name, value in (("uam", uam), ("uam_id", uam_id)):
        if value:
            built[name] = value
    work.write_job(folder, state="done", step="done", failed=failed, pack=pack, ended=ended,
                   built=built)
    return {"pack": pack, "failed": failed}


def cmd_job_run(args):
    """The job itself, started by shaders; its output is the job log."""
    if len(args) != 3 or args[0] != "shaders":
        raise core.Failure("usage", "usage: job-run shaders <folder> <id>")
    folder, run_id = args[1:]
    profiles.profile_dir(folder)
    work.pin_version(folder)  # as shaders chose it, inherited
    home = work.job_dir(folder)
    os.makedirs(home, exist_ok=True)
    lock = work.JobLock(home)
    # job_running() has the lock for a moment to see whether it is free.
    if not lock.acquire(wait=LOCK_WAIT):
        raise core.Failure("running", _ALREADY)
    try:
        _pack_lock(home).release()
        log = os.path.join(home, work.JOB_LOG)
        work.write_job(folder, id=run_id, kind="shaders", state="running", pid=os.getpid(),
                       started=time.time(), ended=None,
                       log_from=_log_end(log), step="start", error="", fix=None, failed=None,
                       skipped=0, pack="")
        core.emit("log", level="info", text="work folder: %s bytes free" % work.free_bytes(home))
        info = profiles.game_info(folder)
        if os.environ.get(JOB_DUMP_ENV):
            info["local"]["exefs"] = os.environ[JOB_DUMP_ENV]
        return _build(folder, info)
    except core.Failure as e:
        work.write_job(folder, state="failed", error=e.text, fix=e.fix or None, ended=time.time())
        raise
    except Exception as e:
        work.write_job(folder, state="failed", error=core.redact(str(e)), ended=time.time())
        raise
    finally:
        lock.release()


def _pack_lock(home):
    """The lock on writing the finished pack in its other form, taken."""
    lock = work.JobLock(home, work.PACK_LOCK)
    if not lock.acquire(wait=LOCK_WAIT):
        raise core.Failure("running", "The shader pack is being made smaller. Try again when that is done.")
    return lock


def cmd_shrink_pack(args):
    """Writes the game's finished pack again in its small form. No shader is
    built. Stopped or failed, it leaves the pack as it was."""
    core.usage(args, 1, "usage: shrink-pack <folder>")
    folder = args[0]
    info = profiles.game_info(folder)
    pack = profiles.local_path(info, "shader_pack")
    if not (pack and os.path.isfile(pack)):
        raise core.Failure("no_pack", "There is no shader pack here to make smaller.",
                           "Build the shader pack.")
    python = tools.shader_python()
    good, detail = tools.shader_python_problem(python)
    if not good:
        raise core.Failure("no_python", detail, tools.fix_for("shader_python"))
    home = work.job_dir(folder)
    os.makedirs(home, exist_ok=True)
    # A build would write the same file. It takes its own lock first and then
    # looks at this one, so one of the two sees the other.
    build = work.JobLock(home)
    if not build.acquire(wait=LOCK_WAIT):
        raise core.Failure("running", _ALREADY)
    try:
        lock = _pack_lock(home)
    finally:
        build.release()
    try:
        before = pack_bytes(pack)
        program = core.Running(core.python_argv(
            python, core.repo_path("tools", "host", "o2n_shpack.py"), "--make-small", pack))
        last = ""
        for last in program:
            now = _progress_of(last)
            if now:
                core.progress(*now[0], **now[1])
            else:
                core.say(last)
        if program.code:
            raise core.Failure("tool_failed", core.redact(last), core.SEE_ACTIVITY)
        return {"pack": pack, "before": before, "after": pack_bytes(pack)}
    finally:
        lock.release()


def pack_bytes(pack):
    return sum(os.path.getsize(path) for path in core.sdftp().pack_parts(pack))


# --- following and stopping it -------------------------------------------------------

def _job_of(args, usage):
    """The folder argument, with this process pinned to its job's version."""
    core.usage(args, 1, usage)
    profiles.profile_dir(args[0])
    work.pin_version(args[0], work.job_version(args[0]))
    return args[0]


def cmd_job_status(args):
    return {"job": work.read_job(_job_of(args, "usage: job-status <folder>"))}


def _pass_on(raw):
    """A line of the job log as a line of this command."""
    text = raw.decode("utf-8", "replace")
    try:
        said = json.loads(text)
    except ValueError:
        said = {"t": "log", "level": "warn", "text": text}
    kind = said.get("t")
    if kind == "error":
        core.emit("log", level="warn", text=said.get("text", ""))
    elif kind in ("log", "progress"):
        core.emit(kind, **{key: value for key, value in said.items() if key != "t"})


def _follow(folder, log, position):
    """Passes the log on until the job has ended and all of it is read."""
    rest = b""
    while True:
        alive = work.job_running(folder)
        try:
            with open(log, "rb") as f:
                f.seek(position)
                new = f.read()
        except OSError:
            new = b""
        position += len(new)
        *lines, rest = (rest + new).split(b"\n")
        for line in lines:
            _pass_on(line)
        if not (alive or new):
            return
        time.sleep(0.5)


def cmd_job_watch(args):
    folder = _job_of(args, "usage: job-watch <folder>")
    job = work.read_job(folder)
    if not job:
        raise core.Failure("no_job", "No shader pack has been built here yet.")
    _follow(folder, os.path.join(work.job_dir(folder), work.JOB_LOG), job.get("log_from", 0))
    job = work.read_job(folder) or {"state": "stopped"}  # it ended before it wrote anything
    if job.get("state") == "failed":
        raise core.Failure("job_failed", job.get("error") or "The build stopped.",
                           job.get("fix") or core.SEE_ACTIVITY)
    if job.get("state") == "stopped":
        raise core.Failure("job_stopped", "The build was stopped before it ended.",
                           "Start it again: it goes on from what is finished.")
    return {"job": job}


def _wait_while_running(folder, seconds):
    until = time.time() + seconds
    while work.job_running(folder) and time.time() < until:
        time.sleep(0.2)
    return work.job_running(folder)


def _end(folder, pid):
    """Ends the job and the tools it started."""
    if os.name == "nt":
        core.captured(["taskkill", "/T", "/F", "/PID", str(pid)])
        return
    import signal

    def send(number):
        try:
            os.killpg(pid, number)
        except ProcessLookupError:
            pass

    send(signal.SIGTERM)
    if _wait_while_running(folder, 15):
        send(signal.SIGKILL)


def cmd_job_stop(args):
    folder = _job_of(args, "usage: job-stop <folder>")
    if not work.job_running(folder):
        return {"stopped": False}
    # The holder writes its process ID first; give it a moment.
    until = time.time() + 10
    job = work.read_job_file(folder) or {}
    while job.get("state") != "running" and time.time() < until:
        time.sleep(0.1)
        job = work.read_job_file(folder) or {}
    pid = int(job.get("pid") or 0)
    if not (pid and work.job_running(folder)):
        return {"stopped": False}
    _end(folder, pid)
    if _wait_while_running(folder, 10):
        raise core.Failure("stop_failed", "The build did not stop.")
    work.write_job(folder, state="stopped", ended=time.time())
    return {"stopped": True}
