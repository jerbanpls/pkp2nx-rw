# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The movie pack: re-encoding the movies the console cannot keep up with
(tools/host/o2n_movies.py), checking a pack against the dump, and what state
says about it."""
import hashlib
import json
import os
import re
import subprocess
import sys

import engine_core as core
import engine_dumps as dumps
import engine_profiles as profiles
import engine_tools as tools
import engine_work as work

MOVIES_CHECK_NAME = "check.json"  # in the game's movie work folder: the last check
# Stays while a re-encode has not ended (stopped, failed, app closed): the
# finished movies are kept, and the next run goes on from them.
MOVIES_RUN_NAME = "run.json"
_SAID = "o2n_movies: "
_CHECK_LINE = _SAID + "check: "
_COUNTS = re.compile(r"o2n_movies: (\d+) WebM movies, (\d+) larger")
_SEE_LOG = core.SEE_ACTIVITY


def movie_options(_keys=None):
    """Always the largest size and 30 fps: the console's decoder manages no
    more. The movie_size and movie_fps older apps wrote are not read."""
    defaults = core.profile_mod().MOVIE_DEFAULTS
    return {"size": defaults["movie_size"], "fps": defaults["movie_fps"]}


def movies_tool():
    return os.environ.get("O2N_MOVIES") or core.repo_path("tools", "host", "o2n_movies.py")


def _work(folder, *names):
    return os.path.join(work.job_dir(folder), "movies", *names)


def movie_target(folder):
    """packs/<folder>/movies.pack of the output folder, else in the work
    folder."""
    shaders = work.pack_target(folder, work.work_version(folder))
    if shaders:
        return os.path.join(os.path.dirname(shaders), "movies.pack")
    return _work(folder, "movies.pack")


# --- what an answer holds for ------------------------------------------------------

def movies_run_key(info):
    return {"romfs": profiles.dump_paths(info)[1], "options": movie_options()}


def movies_unfinished(folder, info):
    """A re-encode of this dump with these options began and did not end."""
    kept = core.read_json(_work(folder, MOVIES_RUN_NAME))
    return kept is not None and kept == movies_run_key(info)


def movies_check_path(folder):
    return _work(folder, MOVIES_CHECK_NAME)


def movies_check_key(info):
    """The chosen pack, the dump and its modules, the options and the tool."""
    pack = os.path.expanduser(info["local"].get("movie_pack") or "")
    if pack:
        pack = os.path.abspath(pack)
    romfs = profiles.dump_paths(info)[1]
    reader = core.repo_path("tools", "shaders", "o2n_cra.py")
    return {"pack": pack, "pack_file": work.file_stamp(pack) if pack else None,
            "romfs": romfs, "romfs_files": work.tree_stamp(romfs),
            "dump": work.dump_stamp(info), "options": movie_options(),
            "tool": [work.file_sum(movies_tool()), work.file_sum(reader)]}


def _checked(movies, wanted):
    return {"movies": movies, "wanted": wanted, "missing": [], "stale": []}


def save_movies_check(folder, info, result):
    path = movies_check_path(folder)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    core.write_json(path, {"key": movies_check_key(info), "result": result})


# --- state ----------------------------------------------------------------------------

def _answer(status, wanted, missing, text, **more):
    return {"status": status, "wanted": wanted, "missing": missing, "text": text, **more}


def _plural(n):
    return "" if n == 1 else "s"


def _made_differently(made):
    now = movie_options()
    rate = "original frame rates" if made["fps"] == "original" else made["fps"] + " fps"
    return "The movie pack was made at %s, %s: re-encode it (%s at 30 fps)." % (
        made["size"], rate, now["size"])


def _last_check(info, folder):
    """(the kept check's result, the key it is asked for)."""
    if not profiles.dump_check(info)[0]:
        return None, None
    key = movies_check_key(info)
    kept = core.read_json(movies_check_path(folder))
    if isinstance(kept, dict) and kept.get("key") == key:
        return kept.get("result"), key
    return None, key


def movies_state(info, folder):
    """{status, text, wanted, missing}. status: complete, incomplete (lacks
    movies or made for another dump), missing (needed, none chosen),
    not_needed, no_file (the chosen pack is gone), unknown (movies-check has
    not seen this pack and dump; "check" names what a check would hold for)."""
    pack = os.path.expanduser(info["local"].get("movie_pack") or "")
    if pack and not os.path.isfile(pack):
        return _answer("no_file", None, None, "%s is not there. If it is on another drive, "
                       "connect it, then Refresh." % pack)
    result, key = _last_check(info, folder)
    if not isinstance(result, dict):
        # A front end checks again when this changes.
        short = hashlib.sha1(json.dumps(key, sort_keys=True).encode()).hexdigest()[:16] \
            if key else ""
        return _answer("unknown", None, None, "", check=short)
    try:
        wanted = int(result.get("wanted") or 0)
        lacking = sum(len(result.get(name) or []) for name in ("missing", "stale"))
    except (TypeError, ValueError):
        return _answer("unknown", None, None, "")
    if wanted == 0:
        return _answer("not_needed", 0, 0, "No movie of this game needs re-encoding.")
    if not pack:
        return _answer("missing", wanted, wanted, "%d movie%s of this game need%s re-encoding." %
                       (wanted, _plural(wanted), "s" if wanted == 1 else ""))
    if lacking:
        return _answer("incomplete", wanted, lacking, "The movie pack lacks %d of the %d movies "
                       "that need re-encoding: re-encode it." % (lacking, wanted))
    # A check finds the movies, not how they were made: the app's record
    # beside the pack does. Without one the pack is taken as it is.
    made = info.get("movie_pack_made")
    if made and made != movie_options():
        return _answer("incomplete", wanted, 0, _made_differently(made))
    return _answer("complete", wanted, 0,
                   "All %d movies that need re-encoding are in the pack." % wanted)


# --- the commands -----------------------------------------------------------------

def _ready(args, usage):
    """The checks movies and movies-check share: (folder, info)."""
    core.usage(args, 1, usage)
    folder = args[0]
    profiles.profile_dir(folder)
    work.pin_version(folder)
    info = profiles.game_info(folder)
    good, detail = profiles.dump_check(info)
    if not good:
        raise core.Failure("no_dump", detail, "Choose the dump first.")
    if info["loads_modules"] and not work.have_modules(info):
        # Movies inside an archive are found through the modules' file tables.
        raise core.Failure("no_modules", "The game's modules are not fetched yet.",
                           "Fetch them first, in the step Game modules.")
    return folder, info


def _tool_line(*args):
    # -u: its lines come as it works.
    return core.python_argv(sys.executable, "-u", movies_tool(), *args)


class _Encoding:
    """The re-encode's output, followed line by line."""

    def __init__(self):
        self.total, self.done = 0, 0
        self.found = None  # movies in the game
        self.error = None

    def read(self, line):
        core.say(line)
        counts = _COUNTS.match(line)
        if counts:
            self.found, self.total = int(counts.group(1)), int(counts.group(2))
        more = {}
        if line.startswith("  encoded "):
            self.done += 1
            left = re.search(r", about (\d+) s left$", line)
            if left:
                secs = int(left.group(1))
                more = {"eta": secs, "left": core.time_left_text(secs)}
        elif self.error is None and line.startswith(_SAID) and not counts \
                and " range(s), " not in line:
            self.error = line[len(_SAID):]
        self.report("Re-encoding" if self.total else "Looking for movies", **more)

    def report(self, text, **more):
        core.progress("movies", self.done, self.total, "movies", text, **more)


def _encode(info, folder, out):
    made = movie_options()
    store = _work(folder)
    os.makedirs(store, exist_ok=True)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    cores = os.cpu_count() or 2
    jobs = max(1, min(2, cores // 4))
    argv = _tool_line("--jobs", str(jobs), "--threads", str(max(1, min(8, cores // jobs))),
                      "--max", made["size"], "--fps", made["fps"], "--pack", out,
                      profiles.dump_paths(info)[1], store)
    core.write_json(_work(folder, MOVIES_RUN_NAME), movies_run_key(info))
    run = _Encoding()
    run.report("Looking for movies")
    program = core.Running(argv)
    for line in program:
        run.read(core.redact(line))
    if program.code:
        raise core.Failure("movies_failed", "Re-encoding stopped: %s" %
                           (run.error or "exit %d" % program.code), _SEE_LOG)
    return run


def _drop_own_pack(folder, out):
    """Nothing to re-encode with these options: the app's older pack goes, and
    the next copy takes it off the card. A pack chosen by hand stays."""
    chosen = dumps.version_local(folder)["movie_pack"] or ""
    if core.full(chosen) != os.path.abspath(out):
        return
    for path in (out, out + ".json"):
        if os.path.isfile(path):
            os.remove(path)
    dumps.choose_pack(folder, "movie_pack", "")


def cmd_movies(args):
    """Re-encodes the movies larger than 1280x720 or faster than 30 fps into a
    movie pack and chooses it. The options it was made with go beside it."""
    folder, info = _ready(args, "usage: movies <folder>")
    problem = tools.ffmpeg_check()[1]
    if problem:
        raise core.Failure("no_ffmpeg", "ffmpeg with VP9: %s." % problem, tools.fix_for("ffmpeg"))
    work.check_output()
    out = movie_target(folder)
    run = _encode(info, folder, out)
    made = movie_options()
    if os.path.isfile(out) or not run.total:
        os.remove(_work(folder, MOVIES_RUN_NAME))
    if not run.total:
        _drop_own_pack(folder, out)
        save_movies_check(folder, profiles.game_info(folder), _checked(run.found, 0))
        return dict(made, count=0, movies=run.found, pack=None)
    if not os.path.isfile(out):
        raise core.Failure("movies_failed", "The re-encode ended without %s." % out, _SEE_LOG)
    core.write_json(out + ".json", made)
    dumps.choose_pack(folder, "movie_pack", out)
    # What was re-encoded is all that needs it, by the check's own rule.
    save_movies_check(folder, profiles.game_info(folder), _checked(run.found, run.total))
    return dict(made, count=run.total, movies=run.found, pack=out)


def _read_check(output, pack):
    """(result or None, the first error line) of a --check or --list run."""
    result, error = None, None
    for line in output.splitlines():
        if line.strip():
            core.say(line.rstrip())
        if line.startswith(_CHECK_LINE):
            try:
                result = json.loads(line[len(_CHECK_LINE):])
            except ValueError:
                pass
        counts = _COUNTS.match(line)
        if counts and not pack:
            result = _checked(int(counts.group(1)), int(counts.group(2)))
        if error is None and line.startswith(_SAID) and not counts \
                and not line.startswith(_CHECK_LINE):
            error = line[len(_SAID):]
    return result, error


def cmd_movies_check(args):
    """With a pack: whether every movie that needs it is in it (--check).
    Without: how many need it (--list). The answer is kept."""
    folder, info = _ready(args, "usage: movies-check <folder>")
    tools.use_bundled_ffmpeg()
    if not tools.which_any("ffprobe"):
        raise core.Failure("no_ffmpeg", "ffmpeg with VP9: ffprobe not found.",
                           tools.fix_for("ffmpeg"))
    pack = os.path.expanduser(info["local"].get("movie_pack") or "")
    if pack and not os.path.isfile(pack):
        return movies_state(info, folder)
    store = _work(folder, "check")
    os.makedirs(store, exist_ok=True)
    made = movie_options()
    mode = ["--check", pack] if pack else ["--list"]
    argv = _tool_line("--max", made["size"], "--fps", made["fps"], *mode,
                      profiles.dump_paths(info)[1], store)
    core.progress("movies-check", 0, 0, "movies", "Checking the movies")
    ran = core.captured(argv, cwd=core.REPO, stdin=subprocess.DEVNULL)
    result, error = _read_check(ran.stdout + "\n" + ran.stderr, pack)
    if ran.returncode or result is None:
        raise core.Failure("movies_failed", "The movie check stopped: %s" %
                           core.redact(error or "exit %d" % ran.returncode), _SEE_LOG)
    save_movies_check(folder, info, result)
    return movies_state(info, folder)
