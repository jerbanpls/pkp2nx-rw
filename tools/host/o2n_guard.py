# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Keeps a computer usable while the tools work on it: the heavy steps run
their programs through a Guard. It leaves processor threads and memory to
everything else, looks at the free memory once a second, and rather waits, or
stops a program and starts it again later, than let the computer run full.

    guard = Guard(jobs, memory, folder, say)
    for item, result in guard.each(items, need, work):

need(item) is what the item is expected to take, in bytes. work(item) runs in
a thread and starts its programs with guard.run(). When the guard stops one,
Stopped goes up through work, which must leave no result behind, and the item
gets another turn."""
import contextlib
import os
import shutil
import subprocess
import sys
import threading
import time

GIB = 1 << 30
MIB = 1 << 20
LEAST_ROOM = 2 * GIB      # left to other programs, or a quarter of the memory
DRIVE_ROOM = 1 * GIB      # left free on the drive that is written to
FIRST_TRY = 128 * MIB     # less than this is not worth a start
COMPILER = 768 * MIB      # what a C++ compiler may need here; the largest took 500
LOOK_EVERY = 1.0          # seconds
TRY_AGAIN = 60            # seconds until a program that was stopped though it ran alone starts
                          # again: this long, then twice, four times ...
MORE = 256 * MIB          # or as soon as this much more is free than at its last start
QUIET = 2 * 60            # seconds with enough free until one more runs at once again
WAIT_AT_MOST = 30 * 60    # seconds without getting on before the build gives up
JOBS_FILE_ENV = "O2N_JOBS_FILE"  # names a file with the number of programs allowed at once now
KILLED = -9               # by the system, on Linux, when memory ran out
NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)


class Stopped(Exception):
    """The guard ended this program to free its memory: not its fault."""


class NoRoom(Exception):
    """Memory or drive stayed too full. What is finished is kept."""


# --- what the computer has ----------------------------------------------------

def _linux():
    values = {}
    with open("/proc/meminfo") as stream:
        for text in stream:
            name, _, rest = text.partition(":")
            if name in ("MemTotal", "MemAvailable"):
                values[name] = 1024 * int(rest.split()[0])
    total, free = values["MemTotal"], values["MemAvailable"]
    limit, left = _group_limit()
    return min(total, limit or total), free if left is None else min(free, left)


def _group_limit():
    """(limit, what is left of it) of the control groups this runs in, as in a
    container; (None, None) without one."""
    limit = left = None
    with contextlib.suppress(OSError, ValueError, StopIteration):
        with open("/proc/self/cgroup") as stream:
            own = next(line for line in stream if line.startswith("0::"))[3:].strip()
        folder = "/sys/fs/cgroup" + own.rstrip("/")
        while folder.startswith("/sys/fs/cgroup"):
            with contextlib.suppress(OSError, ValueError):
                here = int(_first_line(folder, "memory.max"))  # "max": no limit, a ValueError
                used = int(_first_line(folder, "memory.current")) - _file_cache(folder)
                limit = min(limit or here, here)
                left = min(here - used if left is None else left, here - used)
            folder = os.path.dirname(folder)
    return limit, left


def _first_line(folder, name):
    with open(os.path.join(folder, name)) as stream:
        return stream.readline().strip()


def _file_cache(folder):
    """The part of a group's memory that the system takes back when asked."""
    with open(os.path.join(folder, "memory.stat")) as stream:
        return sum(int(line.split()[1]) for line in stream
                   if line.startswith(("inactive_file ", "active_file ")))


def _windows():
    import ctypes
    from ctypes import wintypes

    class Status(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD), ("load", wintypes.DWORD)] + [
            (name, ctypes.c_uint64) for name in
            ("total", "free", "commit_total", "commit_free", "space", "space_free", "more")]

    status = Status(size=ctypes.sizeof(Status))
    if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status)):
        raise OSError("GlobalMemoryStatusEx")
    # Programs also die when the page file cannot grow, with memory still free.
    return status.total, min(status.free, status.commit_free)


def _mac():
    def ask(*argv):
        return subprocess.run(argv, capture_output=True, text=True, check=True).stdout

    pages, size = 0, 4096
    for text in ask("vm_stat").splitlines():
        name, _, count = text.partition(":")
        if "page size of" in text:
            size = int(text.split("page size of")[1].split()[0])
        elif name in ("Pages free", "Pages inactive", "Pages speculative", "Pages purgeable"):
            pages += int(count.strip(" ."))
    return int(ask("sysctl", "-n", "hw.memsize")), pages * size


def memory():
    """(all of the memory, what is free now) in bytes; None if not known."""
    ask = _windows if os.name == "nt" else _mac if sys.platform == "darwin" else _linux
    try:
        return ask()
    except (OSError, ValueError, KeyError, AttributeError, IndexError, subprocess.SubprocessError):
        return None


def threads():
    """The processor threads this program may use."""
    with contextlib.suppress(AttributeError, OSError):
        return len(os.sched_getaffinity(0)) or 1
    return os.cpu_count() or 1


def default_jobs(count=None):
    """Programs at once: all threads but one of up to four, else all but two. They run behind the
    other programs (step_back), so what is in use stays quick."""
    count = count or threads()
    return max(1, count - (1 if count <= 4 else 2))


def build_jobs(count=None, free=None):
    """C and C++ compilers at once when PKP2NX itself is built: one to a thread, but no more than
    the free memory holds. More than that has a small computer swapping."""
    count = count or threads()
    if free is None:
        free = (memory() or (0, count * COMPILER))[1]
    return max(1, min(count, free // COMPILER))


def room_for_others(total):
    return max(LEAST_ROOM, total // 4)


def step_back():
    """This program, and all it starts from now on, run behind the others."""
    if os.name == "nt":
        with contextlib.suppress(OSError, AttributeError):
            import ctypes
            below_normal = 0x4000
            kernel = ctypes.windll.kernel32
            kernel.GetCurrentProcess.restype = ctypes.c_void_p
            kernel.SetPriorityClass(ctypes.c_void_p(kernel.GetCurrentProcess()), below_normal)
        return
    with contextlib.suppress(OSError):
        os.nice(max(0, 10 - os.nice(0)))
    # If memory does run out, Linux ends one of ours and not the desktop.
    with contextlib.suppress(OSError):
        with open("/proc/self/oom_score_adj", "r+") as stream:
            if int(stream.read()) < 500:
                stream.seek(0)
                stream.write("500")


# --- the guard ------------------------------------------------------------------

class _Turn:
    """An item that is being worked on."""

    def __init__(self, item, need, free):
        self.item, self.need = item, need
        self.free = free  # memory at its start if it started alone, else None
        self.program = None
        self.stopped = False
        self.result = self.error = None


class Guard:
    """jobs: programs at once, at most. limit: bytes they may be counted at
    together (None: what is free). folder: where the work is written. look:
    memory(), or a test's."""

    def __init__(self, jobs=None, limit=None, folder=None, say=print, look=memory,
                 clock=time.monotonic):
        self.jobs = self.most = jobs or default_jobs()
        self.jobs_file = os.environ.get(JOBS_FILE_ENV)
        self.quiet_since = 0  # memory was last short, or one more was let in
        self.limit, self.folder, self.say = limit, folder, say
        self.look, self.clock = look, clock
        self.lock = threading.Condition()
        self.own = threading.local()
        self.turns = []
        self.stops = 0
        self.full_since = None  # when the pause began
        self.stuck_since = None  # when a program was first stopped though it ran alone
        self.stuck = 0           # how often since
        self.not_before = 0      # until then nothing of its size starts,
        self.too_large = 0
        self.wanted = 0          # but with this much memory free
        self.seen, self.seen_at = look(), clock()
        self.budget = None
        seen = self.seen
        self.room = room_for_others(seen[0]) if seen else 0
        if seen:
            say("%d at once; %s of %s memory free, %s of it kept for other programs" % (
                self.jobs, _size(seen[1]), _size(seen[0]), _size(self.room)))
        else:
            say("%d at once; how much memory is free is not known" % self.jobs)

    # Called by work(), in its thread.

    def run(self, argv, **how):
        """subprocess.run with its output captured, for one item's program."""
        timeout = how.pop("timeout", None)
        turn = getattr(self.own, "turn", None)
        with self.lock:
            if turn and turn.stopped:
                raise Stopped()
            program = subprocess.Popen(argv, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                       creationflags=NO_WINDOW, **how)
            if turn:
                turn.program = program
        try:
            out, err = program.communicate(timeout=timeout)
        except BaseException:
            program.kill()
            program.communicate()
            raise
        finally:
            if turn:
                with self.lock:
                    turn.program = None
        if turn and (turn.stopped or (program.returncode == KILLED and os.name != "nt")):
            turn.stopped = True
            raise Stopped()
        return subprocess.CompletedProcess(argv, program.returncode, out, err)

    def ask(self, program, talk, timeout=None):
        """talk(program), for a program that stays open and does one item after
        the other. None if it ended or gave no proper answer, and then it is no
        longer there; subprocess.TimeoutExpired if it took too long."""
        turn = getattr(self.own, "turn", None)
        with self.lock:
            if turn and turn.stopped:
                raise Stopped()
            if turn:
                turn.program = program
        late = threading.Event()

        def end():
            late.set()
            program.kill()

        timer = threading.Timer(timeout, end) if timeout else None
        answer = None
        try:
            if timer:
                timer.start()
            answer = talk(program)
        except (OSError, EOFError, ValueError):
            pass
        except BaseException:
            program.kill()
            raise
        finally:
            if timer:
                timer.cancel()
            if turn:
                with self.lock:
                    turn.program = None
        if answer is None:
            program.kill()
            program.wait()
        if turn and (turn.stopped or (program.returncode == KILLED and os.name != "nt"
                                      and not late.is_set() and answer is None)):
            turn.stopped = True
            raise Stopped()
        if answer is None and late.is_set():
            raise subprocess.TimeoutExpired(program.args, timeout)
        return answer

    def _memory(self):
        """memory(), asked again when the last answer is half a second old."""
        now = self.clock()
        if now - self.seen_at >= LOOK_EVERY / 2:
            self.seen, self.seen_at = self.look(), now
        return self.seen

    # Called by the thread that wants the results.

    def each(self, items, need, work):
        """Yields (item, work(item)) as they get done, large ones first where
        they fit. An exception of work's ends it all."""
        waiting = sorted(((need(item), n, item) for n, item in enumerate(items)),
                         key=lambda entry: (-entry[0], entry[1]))
        number = len(waiting)
        try:
            while waiting or self.turns:
                self._start(waiting, work)
                with self.lock:
                    if all(turn.result is None and turn.error is None for turn in self.turns):
                        self.lock.wait(LOOK_EVERY)
                    ended = [t for t in self.turns if t.result is not None or t.error is not None]
                    self.turns = [t for t in self.turns if t not in ended]
                self._watch()
                for turn in ended:
                    if isinstance(turn.error, Stopped):
                        # Again later, with a better idea of what it takes.
                        number += 1
                        waiting.append((turn.need * 3 // 2, number, turn.item))
                        waiting.sort(key=lambda entry: (-entry[0], entry[1]))
                        self._fewer(turn)
                    elif turn.error is not None:
                        raise turn.error
                    else:
                        self.stuck, self.stuck_since = 0, None
                        yield turn.item, turn.result[0]
        finally:
            self._end_all()

    def _allowed(self):
        """Programs at once, now. Whoever started the build may lower the number
        meanwhile, down to 0, which lets those that run finish and starts none:
        the phone app does so by the phone's heat."""
        if not self.jobs_file:
            return self.jobs
        try:
            with open(self.jobs_file) as stream:
                return min(self.jobs, int(stream.read()))
        except (OSError, ValueError):
            return self.jobs

    def _start(self, waiting, work):
        """Starts what there is room for."""
        while waiting and len(self.turns) < self._allowed():
            if not self._drive_has_room():
                return
            place = self._next(waiting)
            if place is None:
                return
            need, _number, item = waiting.pop(place)
            seen = self._memory()
            turn = _Turn(item, need, None if self.turns else seen[1] if seen else 0)
            self.turns.append(turn)
            threading.Thread(target=self._work, args=(turn, work), daemon=True).start()

    def _next(self, waiting):
        """The place of the largest item that fits now, or None."""
        seen = self._memory()
        spare = seen[1] - self.room if seen else None
        if not self.turns:
            # Measured while nothing runs, so that a program that has taken its
            # share is not counted twice, as booked and as no longer free.
            self.budget = min((n for n in (spare, self.limit) if n is not None), default=None)
        if self.budget is None:
            return 0
        fits = self.budget - sum(turn.need for turn in self.turns)
        if spare is not None:
            fits = min(fits, spare)
        paused = self.clock() < self.not_before and not (seen and seen[1] >= self.wanted)
        for place, entry in enumerate(waiting):
            if entry[0] <= fits and not (paused and entry[0] >= self.too_large):
                self._has_room()
                return place
        if self.turns or (paused and waiting[-1][0] >= self.too_large):
            return None
        # Alone, one may try though its estimate does not fit, for estimates are
        # high: from the smallest, and _watch() ends it if it takes too much.
        if not seen or seen[1] >= self.room // 2 + FIRST_TRY:
            self._has_room()
            return len(waiting) - 1
        self._no_room("this computer is short of memory (%s free). Close other programs"
                      % _size(seen[1]))
        return None

    def _watch(self):
        """Ends the largest program when others are about to run short, and
        lets one more in when memory has been enough for a while."""
        seen = self._memory()
        now = self.clock()
        if seen and seen[1] < self.room:
            self.quiet_since = now
        elif self.jobs < self.most and now - self.quiet_since >= QUIET:
            self.jobs, self.quiet_since = self.jobs + 1, now
            self.say("enough memory for %d s: up to %d at once again" % (QUIET, self.jobs))
        if not seen or seen[1] >= self.room // 2:
            return
        with self.lock:
            running = [t for t in self.turns if t.program is not None and not t.stopped]
            if not running or any(t.stopped for t in self.turns):
                return  # nothing to end, or one is ending
            largest = max(running, key=lambda turn: turn.need)
            largest.stopped = True
            with contextlib.suppress(OSError):
                largest.program.kill()
        self.say("only %s memory free: a program was stopped" % _size(seen[1]))

    def _fewer(self, turn):
        """After a program was stopped: fewer at once for now. One that ran
        alone and by its need had no room waits for more memory. Had it room,
        another program took that, and it starts again when it fits; its need
        counts for more each time, should it be the cause after all."""
        self.stops += 1
        self.jobs = max(1, self.jobs // 2)
        self.quiet_since = self.clock()
        self.say("memory ran short (%d times so far): the program starts again later, %d at once "
                 "for now" % (self.stops, self.jobs))
        if turn.free is None or turn.free - turn.need >= self.room // 2:
            return
        now = self.clock()
        why = ("the next piece of work needs more memory than is free (%s). Close other programs"
               % _size(turn.free))
        if self.stuck_since is None:
            self.stuck_since = now
        elif now - self.stuck_since > WAIT_AT_MOST:
            raise NoRoom("stopped after %d minutes: %s and start again; what is finished is kept"
                         % (WAIT_AT_MOST // 60, why))
        pause = TRY_AGAIN * 2 ** self.stuck
        self.stuck += 1
        self.not_before, self.too_large, self.wanted = now + pause, turn.need, turn.free + MORE
        self.say("paused for %d s at most: %s" % (pause, why))

    def _drive_has_room(self):
        """What runs may still finish on a full drive; nothing new starts."""
        free = shutil.disk_usage(self.folder).free if self.folder else DRIVE_ROOM
        if free < DRIVE_ROOM and not self.turns:
            raise NoRoom("the drive is nearly full (%s free in %s). Make room and start again; "
                         "what is finished is kept" % (_size(free), self.folder))
        return free >= DRIVE_ROOM

    def _no_room(self, why):
        now = self.clock()
        if self.full_since is None:
            self.full_since = now
            self.say("paused: %s. It goes on by itself" % why)
        elif now - self.full_since > WAIT_AT_MOST:
            raise NoRoom("stopped after %d minutes: %s and start again; what is finished is kept"
                         % (WAIT_AT_MOST // 60, why))

    def _has_room(self):
        if self.full_since is not None:
            self.say("goes on after a pause of %d s" % (self.clock() - self.full_since))
            self.full_since = None

    def _work(self, turn, work):
        self.own.turn = turn
        result = error = None
        try:
            result = (work(turn.item),)
        except BaseException as problem:  # handed to the thread that waits
            error = problem
        with self.lock:
            turn.result, turn.error = result, error
            self.lock.notify_all()

    def _end_all(self):
        """Nothing goes on alone when the results are no longer wanted."""
        with self.lock:
            for turn in self.turns:
                turn.stopped = True
                if turn.program is not None:
                    with contextlib.suppress(OSError):
                        turn.program.kill()
            until = time.monotonic() + 10
            while any(t.result is None and t.error is None for t in self.turns):
                if time.monotonic() > until or not self.lock.wait(1):
                    break
            self.turns = []


def _size(count):
    return "%.1f GiB" % (count / GIB)


if __name__ == "__main__":  # for scripts/ninja.sh and app/Makefile
    print(build_jobs())
