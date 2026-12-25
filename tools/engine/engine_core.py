# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""What every part of the engine uses: the lines it answers in, failures, the
scripts it runs and small file helpers. Nothing here knows about games."""
import contextlib
import importlib.util
import io
import json
import os
import re
import shutil
import subprocess
import sys
import time

PROTOCOL = "1.15"
ENGINE_DIR = os.path.dirname(os.path.abspath(__file__))
ENTRY = os.path.join(ENGINE_DIR, "o2n_engine.py")
OWN_REPO = os.path.abspath(os.path.join(ENGINE_DIR, os.pardir, os.pardir))
SCRIPTS = os.path.join(OWN_REPO, "scripts")
SOURCE_FILE = ".o2n-source.json"  # o2n_fetch.py leaves it in a checkout it downloaded
SEE_ACTIVITY = "The Activity page has its output."
READER_DONE_IN = 2  # seconds
# Windows: a tool started here opens no console window of its own.
NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)

REPO = OWN_REPO  # the checkout worked in: --repo names another one

with contextlib.suppress(AttributeError, ValueError):
    # A pipe on Windows would take the system's code page.
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
_answers = sys.stdout  # stays, while a script's own prints are caught


# --- the lines ------------------------------------------------------------

def emit(kind, **fields):
    _answers.write("%s\n" % json.dumps({"t": kind, **fields}, ensure_ascii=False))
    _answers.flush()


def progress(task, done, total, unit, text, **more):
    emit("progress", task=task, done=done, total=total, unit=unit, text=text, **more)


# A log ends up in public posts: no addresses, serials or title IDs in it.
_PRIVATE = (("<ip>", re.compile(r"\b\d{1,3}(?:\.\d{1,3}){3}\b")),
            ("<serial>", re.compile(r"\bXA[A-Z]\d{8,}\b")),
            ("<tid>", re.compile(r"\b(?:0x)?0100[0-9A-Fa-f]{12}\b")))


def redact(text):
    for label, pattern in _PRIVATE:
        text = pattern.sub(label, text)
    return text


def say(text, level="info"):
    emit("log", level=level, text=redact(text))


class Failure(Exception):
    """Ends the command with an error line: a code for the front end, a
    sentence for the player and, when there is one, what helps."""

    def __init__(self, code, text, fix=""):
        super().__init__(text)
        self.code = code
        self.text = text
        self.fix = fix


def usage(args, count, text):
    """Refuses a command that did not get `count` arguments."""
    if len(args) != count:
        raise Failure("usage", text)


class _Caught(io.TextIOBase):
    """Stands in for stdout or stderr: each finished line becomes a log line."""

    def __init__(self, level):
        super().__init__()
        self.level = level
        self.everything = []
        self.open_line = ""

    def writable(self):
        return True

    def write(self, text):
        self.everything.append(text)
        *lines, self.open_line = (self.open_line + text).split("\n")
        for line in lines:
            self._tell(line)
        return len(text)

    def flush(self):
        rest, self.open_line = self.open_line, ""
        self._tell(rest)

    def _tell(self, line):
        if line.strip():
            say(line.rstrip(), self.level)


@contextlib.contextmanager
def scripts_output():
    """Around calls into scripts/: their prints are logged, and one that gives
    up (SystemExit) fails with the last thing it said on stderr."""
    out, err = _Caught("info"), _Caught("warn")
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            yield
    except SystemExit as stop:
        if stop.code:
            said = "".join(err.everything).strip().splitlines()
            why = said[-1] if said else "the step stopped (exit %s)" % stop.code
            # Without the name of the script in front.
            raise Failure("step_failed", redact(re.sub(r"^[a-z\-]+: ", "", why)))
    finally:
        out.flush()
        err.flush()


# --- the checkout's own scripts, as modules ---------------------------------

_loaded = {}


def load(name, path):
    if name not in _loaded:
        spec = importlib.util.spec_from_file_location(name, path)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        _loaded[name] = module
    return _loaded[name]


def script(name, file):
    """One of scripts/ (some have a dash in the file name)."""
    if SCRIPTS not in sys.path:
        sys.path.insert(0, SCRIPTS)  # they import each other
    return load(name, os.path.join(SCRIPTS, file))


def profile_mod():
    """The reader of the profiles, the same one that the scripts use."""
    return script("o2n_profile", "o2n_profile.py")


def pack_game():
    return script("pack_game", "pack-game.py")


def sdftp():
    return script("sdftp", "sdftp.py")


def shbuild_mod():
    """The shader builder of the checkout worked in: it knows which compiler
    made a pack and what another one would change."""
    return load("o2n_shbuild", repo_path("tools", "shaders", "o2n_shbuild.py"))


# --- programs ---------------------------------------------------------------

def python_argv(program, *args):
    """A Python tool's command line, apart from the user's own Python setup."""
    return [program, "-I", "-X", "utf8", *args]


def captured(argv, **kw):
    """Runs a program to its end; its output as text."""
    return subprocess.run(argv, capture_output=True, encoding="utf-8", errors="replace",
                          creationflags=NO_WINDOW, **kw)


class Running:
    """A program whose lines (stdout and stderr together) are read while it
    works. After the loop, `code` is its exit code."""

    def __init__(self, argv, env=None):
        self.code = None
        self._p = subprocess.Popen(argv, cwd=REPO, env=env, stdin=subprocess.DEVNULL,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   encoding="utf-8", errors="replace", creationflags=NO_WINDOW)

    def __iter__(self):
        for raw in self._p.stdout:
            line = raw.rstrip()
            if line:
                yield line
        self.code = self._p.wait()


# --- a build that waits for memory (tools/host/o2n_guard.py) -----------------------

_PAUSED = re.compile(r"(?:o2n_\w+:| ) paused\b[^:]*: (.*)")
_GOES_ON = re.compile(r"(?:o2n_\w+:| ) goes on after a pause")


def pause_said(line):
    """The text for the player when a tool says it pauses, "" when it says it
    goes on, None for any other line."""
    found = _PAUSED.match(line)
    if found:
        return "paused: " + found.group(1)
    return "" if _GOES_ON.match(line) else None


# --- files ------------------------------------------------------------------

def repo_path(*parts):
    return os.path.join(REPO, *parts)


def full(path):
    """A path as typed, made absolute."""
    return os.path.abspath(os.path.expanduser(path))


def read_json(path):
    """What a JSON file holds; None when it is not there or damaged."""
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def replace_text(path, text):
    """Writes a file in one move: a reader sees the old text or the new one.
    Windows refuses the move while a reader has the file open, which is over in
    a moment."""
    part = "%s.%d.tmp" % (path, os.getpid())
    try:
        with open(part, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        until = time.monotonic() + READER_DONE_IN
        while True:
            try:
                return os.replace(part, path)
            except PermissionError:
                if os.name != "nt" or time.monotonic() > until:
                    raise
            time.sleep(0.02)
    except OSError:
        with contextlib.suppress(OSError):
            os.unlink(part)
        raise


def write_json(path, value, **layout):
    replace_text(path, json.dumps(value, **layout))


def under(path, folder):
    """`path` is `folder` or lies in it (both already resolved)."""
    return path == folder or path.startswith(folder + os.sep)


def listing(names, word="and"):
    """a, b and c"""
    names = list(names)
    if len(names) < 2:
        return "".join(names)
    return "%s %s %s" % (", ".join(names[:-1]), word, names[-1])


def not_there(path, then="Refresh"):
    """The message for a chosen file or folder that cannot be found."""
    return "%s is not there. If it is on another drive, connect it, then %s." % (path, then)


# --- what this checkout is --------------------------------------------------

def platform_name():
    for start, name in (("linux", "linux"), ("win32", "windows"), ("cygwin", "windows"),
                        ("darwin", "macos")):
        if sys.platform.startswith(start):
            return name
    return sys.platform


def checkout_source(path):
    """{owner, repo, ref, commit} of a downloaded checkout, else None."""
    found = read_json(os.path.join(path, SOURCE_FILE))
    return found if isinstance(found, dict) else None


def git_commit(path):
    git = shutil.which("git")
    if git and os.path.isdir(os.path.join(path, ".git")):
        try:
            asked = captured([git, "-C", path, "rev-parse", "--short=12", "HEAD"], timeout=10)
        except (OSError, subprocess.SubprocessError):
            return None
        return asked.stdout.strip() or None
    return ((checkout_source(path) or {}).get("commit") or "")[:12] or None


def runtime_version():
    try:
        with open(repo_path("include", "o2n", "version.h"), encoding="utf-8") as f:
            found = re.search(r'O2N_VERSION\s+"([^"]+)"', f.read())
    except OSError:
        return None
    return found and found.group(1)


from_env_file = set()  # the settings that came from the checkout's .env


def load_env_file():
    """The checkout's .env, as scripts/env.sh reads it. What the environment
    has already (the front end's settings) is not touched."""
    try:
        with open(repo_path(".env"), encoding="utf-8") as f:
            rows = f.read().splitlines()
    except OSError:
        return
    for row in rows:
        row = row.strip()
        if row.startswith("#"):
            continue
        if row.startswith("export "):
            row = row[len("export "):]
        name, is_setting, value = (part.strip() for part in row.partition("="))
        if not is_setting or name in os.environ or \
                not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name):
            continue
        if len(value) > 1 and value[0] in "'\"" and value[-1] == value[0]:
            value = value[1:-1]
        os.environ[name] = os.path.expanduser(os.path.expandvars(value))
        from_env_file.add(name)


def time_left_text(secs, this_part=False):
    """"about 1 h 35 min left"; from 10 minutes on in steps of 5."""
    secs = max(int(secs), 0)
    if secs < 60:
        said = "less than a minute"
    else:
        minutes = (secs + 30) // 60
        if minutes >= 10:
            minutes = 5 * ((minutes + 2) // 5)
        hours, minutes = divmod(minutes, 60)
        parts = [("%d h", hours), ("%d min", minutes)]
        said = "about " + " ".join(unit % n for unit, n in parts if n)
    return "%s left%s" % (said, " in this part" if this_part else "")
