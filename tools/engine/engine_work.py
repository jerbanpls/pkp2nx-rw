# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The app's own files for a game: its work folder (one per version for a
profile of several), the shader job's record and lock, the output folder, and
the stamps that say what something was built from."""
import hashlib
import os
import shutil
import sys
import time

import engine_core as core
import engine_profiles as profiles

JOB_FILE = "job.json"
JOB_LOG = "job.log"
JOB_LOCK = "job.lock"
PACK_LOCK = "pack.lock"  # while the finished pack is written again, which is no job
# Free space the work on one game's shaders wants. For 130,000 of them the
# extraction takes 4.4 GB, the store 7.4 and the pack 3.9 (docs/usage.md).
WORK_FREE = 20 << 30
KEPT_FILE = "packs.json"  # a version's packs while another version is chosen
PACK_KEYS = ("shader_pack", "movie_pack")
HASHES_NAME = "hashes.json"  # {path: [size, mtime_ns, sha1]}


# --- the folders ----------------------------------------------------------------

def default_work_root():
    """A data folder of this user, away from the checkout (make clean empties
    build/)."""
    if os.name == "nt":
        data = os.environ.get("LOCALAPPDATA") or os.path.expanduser("~\\AppData\\Local")
        return os.path.join(data, "Ounce2NX", "work")
    if sys.platform == "darwin":
        return os.path.expanduser("~/Library/Application Support/Ounce2NX/work")
    data = os.environ.get("XDG_DATA_HOME") or os.path.expanduser("~/.local/share")
    return os.path.join(data, "ounce2nx", "work")


def work_root():
    """O2N_WORK, else the default."""
    chosen = core.profile_mod().user_path(os.environ.get("O2N_WORK", ""))
    return core.full(chosen or default_work_root())


def _game(folder):
    return os.path.join(profiles.games_dir(), folder)


def work_version(folder):
    """For a profile of several versions the one in use: the chosen dump's,
    or the one this process is pinned to. Else None."""
    return core.profile_mod().chosen_version(_game(folder))


def pin_version(folder, version=None):
    """Holds this process, and the programs it starts, to one version while
    the choice may change. Returns it."""
    held = work_version(folder) if version is None else version
    if held is not None:
        os.environ[core.profile_mod().PIN_ENV] = "%s:%d" % (folder, held)
    return held


def job_dir(folder, version=None):
    top = os.path.join(work_root(), folder)
    number = work_version(folder) if version is None else version
    if number is None:
        return top
    return core.profile_mod().version_folder(top, _game(folder), number)


def pack_target(folder, version=None):
    """The shader pack's place in the output folder, or None without one."""
    return core.profile_mod().pack_path(folder, version, _game(folder))


def new_pack(folder):
    """Where the next build writes the shader pack."""
    return pack_target(folder, work_version(folder)) or os.path.join(job_dir(folder), "shaders.pack")


def game_versions(folder):
    """The versions of a game, [None] for a profile of one."""
    return core.profile_mod().versions(_game(folder)) or [None]


def output_problem():
    """Why titles and packs may not go to the chosen output folder, or None.
    Packs are private: in the checkout only under private/, which git ignores
    and make clean leaves."""
    out = core.profile_mod().output_root()
    if not out:
        return None
    try:
        inner = os.path.relpath(out, core.REPO)
    except ValueError:  # Windows: on another drive, so outside
        return None
    first = inner.split(os.sep)[0]
    if first == "private" or (first == ".." and inner != "."):
        return None
    return ("%s is inside the checkout, where git would see the titles and shader packs (and "
            "make clean empties build): choose a folder outside it, or its private folder" % out)


def check_output():
    problem = output_problem()
    if problem:
        raise core.Failure("bad_output", problem, "Choose another output folder under Setup.")


def free_bytes(path):
    """Free space where `path` is or would be made, or None."""
    while path and not os.path.exists(path):
        parent = os.path.dirname(path)
        if parent == path:
            break
        path = parent
    try:
        return shutil.disk_usage(path).free
    except OSError:
        return None


# --- the packs kept with a version -------------------------------------------

def read_kept(folder, version):
    kept = core.read_json(os.path.join(job_dir(folder, version), KEPT_FILE))
    if not isinstance(kept, dict):
        return {}
    return {key: str(kept.get(key) or "") for key in PACK_KEYS}


def write_kept(folder, version, kept):
    """Keeps `kept` with a version; nothing to keep removes the file."""
    home = job_dir(folder, version)
    path = os.path.join(home, KEPT_FILE)
    if kept:
        os.makedirs(home, exist_ok=True)
        core.write_json(path, kept, indent=1)
    elif os.path.isfile(path):
        os.remove(path)


# --- the shader job's record and lock -----------------------------------------

def _lock_byte(f, take):
    """Takes (without waiting) or gives back the lock on an open file."""
    if os.name == "nt":
        import msvcrt
        f.seek(0)
        msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK if take else msvcrt.LK_UNLCK, 1)
    else:
        import fcntl
        fcntl.flock(f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB if take else fcntl.LOCK_UN)


class JobLock:
    """<work folder>/job.lock, held by a running job for all its life. The
    system gives it up however its holder ends."""

    def __init__(self, d, name=JOB_LOCK):
        self.path = os.path.join(d, name)
        self._held = None

    def acquire(self, wait=0.0):
        """Takes the lock; False if another still has it after `wait` seconds."""
        try:
            f = open(self.path, "a+b")
        except OSError:
            return False
        until = time.monotonic() + wait
        while True:
            try:
                _lock_byte(f, True)
                break
            except OSError:
                if time.monotonic() >= until:
                    f.close()
                    return False
                time.sleep(0.02)
        self._held = f
        return True

    def release(self):
        f, self._held = self._held, None
        if f is None:
            return
        try:
            _lock_byte(f, False)
        except OSError:
            pass
        f.close()


def job_running(folder, version=None):
    """Whether the lock is held: job.json still says "running" after a reboot."""
    home = job_dir(folder, version)
    if not os.path.isfile(os.path.join(home, JOB_LOCK)):
        return False
    probe = JobLock(home)
    free = probe.acquire()
    if free:
        probe.release()
    return not free


def read_job_file(folder, version=None):
    return core.read_json(os.path.join(job_dir(folder, version), JOB_FILE))


def read_built(folder, version=None):
    """What job.json says of the last finished pack; {} without one."""
    return (read_job_file(folder, version) or {}).get("built") or {}


def read_job(folder, version=None):
    """The job's record with a state that is true now, or None."""
    record = read_job_file(folder, version)
    if job_running(folder, version):
        return {"state": "running"} if record is None else dict(record, state="running")
    if record is not None and record.get("state") == "running":
        record["state"] = "stopped"  # it ended without saying so
    return record


def write_job(folder, version=None, **fields):
    """Merges fields into job.json."""
    home = job_dir(folder, version)
    os.makedirs(home, exist_ok=True)
    record = read_job_file(folder, version) or {}
    record.update(fields)
    core.write_json(os.path.join(home, JOB_FILE), record, indent=1)
    return record


def job_version(folder):
    """The version whose job to follow or stop: the one being built (a game
    builds one at a time), else the one in use."""
    several = core.profile_mod().versions(_game(folder))
    if not several:
        return None
    current = work_version(folder)
    others = [v for v in several if v != current]
    return next((v for v in [current] + others if job_running(folder, v)), current)


# --- what something was built from ------------------------------------------

def file_stamp(path):
    try:
        info = os.stat(path)
    except OSError:
        return None
    return [info.st_size, info.st_mtime_ns]


_hashes = None


def _read_hashes(cache):
    found = core.read_json(cache)
    return found if isinstance(found, dict) else {}


def _sha1_of(path):
    digest = hashlib.sha1()
    try:
        with open(path, "rb") as f:
            while True:
                block = f.read(1 << 20)
                if not block:
                    return digest.hexdigest()
                digest.update(block)
    except OSError:
        return None


def file_sum(path):
    """A file's sha1, or None. It is kept in the work folder by path, size and
    date, so that state does not read a large file each time."""
    global _hashes
    path = os.path.abspath(path)
    stamp = file_stamp(path)
    if stamp is None:
        return None
    cache = os.path.join(work_root(), HASHES_NAME)
    if _hashes is None:
        _hashes = _read_hashes(cache)
    entry = _hashes.get(path)
    if isinstance(entry, list) and len(entry) == 3 and entry[:2] == stamp:
        return entry[2]
    digest = _sha1_of(path)
    if digest is None or file_stamp(path) != stamp:  # it changed under the read
        return None
    _hashes[path] = stamp + [digest]
    # Another engine may have written meanwhile. Entries of files that are
    # gone or different now are left behind.
    both = {**_read_hashes(cache), **_hashes}
    _hashes = {name: kept for name, kept in both.items()
               if isinstance(kept, list) and len(kept) == 3 and file_stamp(name) == kept[:2]}
    try:
        # Fails without a work folder: none is made just for this.
        core.write_json(cache, _hashes)
    except OSError:
        pass
    return digest


def file_hash(path):
    """A file's sha1, read every time."""
    return _sha1_of(path)


def _modules_in(folder):
    names = os.listdir(folder) if os.path.isdir(folder) else []
    return [name for name in names if name.endswith(".nro")]


def code_stamp(exefs, mdir):
    """The dump's code and modules by content, wherever they are: a moved or
    newly extracted copy has the same stamp."""
    modules = sorted([name, file_sum(os.path.join(mdir, name))] for name in _modules_in(mdir))
    main, npdm = (file_sum(os.path.join(exefs, name)) for name in ("main", "main.npdm"))
    return {"main": main, "npdm": npdm, "modules": modules}


def dump_stamp(info):
    exefs, _romfs, mdir = profiles.dump_paths(info)
    return code_stamp(exefs, mdir)


def place_stamp(info):
    """The kind of record from before stamps by content (a build an older
    engine started still writes it): the folder, sizes and dates."""
    exefs, _romfs, mdir = profiles.dump_paths(info)
    modules = sorted([name] + (file_stamp(os.path.join(mdir, name)) or [])
                     for name in _modules_in(mdir))
    return {"exefs": exefs, "main": file_stamp(os.path.join(exefs, "main")),
            "npdm": file_stamp(os.path.join(exefs, "main.npdm")), "modules": modules}


def old_stamp(stamp):
    """Whether it is of place_stamp's kind: only that one names the folder."""
    return isinstance(stamp, dict) and "exefs" in stamp


def same_dump(stamp, info):
    """Whether a stamp of either kind fits the chosen dump."""
    now = place_stamp if old_stamp(stamp) else dump_stamp
    return stamp == now(info)


def upgrade_built_stamp(folder, info):
    """While the dump is where it was, an old record of the finished pack is
    rewritten by content, so that the pack stays good when the dump moves.
    Not while a build holds the folder."""
    lock = JobLock(job_dir(folder))
    if not lock.acquire():
        return
    try:
        built = read_built(folder)
        stamp = built.get("stamp")
        if old_stamp(stamp) and same_dump(stamp, info):
            write_job(folder, built=dict(built, stamp=dump_stamp(info)))
    except OSError:
        pass
    finally:
        lock.release()


# --- the modules fetched from the console --------------------------------------

def have_modules(info):
    return bool(_modules_in(profiles.dump_paths(info)[2]))


def carry_modules(old, new):
    """Another copy of the same dump was chosen: the fetched modules come
    along. A failure is only a warning, they can be fetched again."""
    old, new = (core.full(p).rstrip("/\\") for p in (old, new))
    source, target = (os.path.join(os.path.dirname(p), "modules") for p in (old, new))
    if old == new or source == target or not os.path.isdir(source):
        return
    wanted = [n for n in sorted(_modules_in(source))
              if not os.path.exists(os.path.join(target, n))]
    if not wanted:
        return
    for name in ("main", "main.npdm"):
        here = file_sum(os.path.join(old, name))
        if here is None or file_sum(os.path.join(new, name)) != here:
            return  # another version, or the old dump is gone
    try:
        os.makedirs(target, exist_ok=True)
        for name in wanted:
            whole = os.path.join(target, name)
            shutil.copyfile(os.path.join(source, name), whole + ".part")
            os.replace(whole + ".part", whole)
    except OSError as e:
        core.emit("log", level="warn",
                  text="Modules not copied from %s: %s" % (source, e.strerror or e))
        return
    core.emit("log", level="info", text="Copied %d module%s from %s" % (
        len(wanted), "s" if len(wanted) != 1 else "", source))


def tree_stamp(top):
    """[files, bytes, newest date] of a folder: a RomFS put back or extracted
    again at the same place differs."""
    count = total = newest = 0
    for place, _dirs, names in os.walk(top):
        for name in names:
            try:
                found = os.stat(os.path.join(place, name))
            except OSError:
                continue
            count += 1
            total += found.st_size
            newest = max(newest, int(found.st_mtime))
    return [count, total, newest]
