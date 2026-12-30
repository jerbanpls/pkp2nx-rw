# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The guard of the heavy steps (tools/host/o2n_guard.py) with made-up memory
readings: it starts no more than fits, pauses, ends a program that takes too
much and starts it again, and stops cleanly."""
import contextlib
import os
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "host"))
import o2n_guard as guard  # noqa: E402

GIB = guard.GIB
SLEEP = [sys.executable, "-c", "import time; time.sleep(30)"]
QUICK = [sys.executable, "-c", "print('done')"]


class Memory:
    """A computer with `total` memory of which `free` is free."""

    def __init__(self, total, free):
        self.total, self.free = total, free

    def __call__(self):
        return int(self.total), int(self.free)


class Clock:
    """Seconds that pass `rate` times as fast."""

    def __init__(self, rate=1):
        self.rate, self.start = rate, time.monotonic()

    def __call__(self):
        return (time.monotonic() - self.start) * self.rate


class Quick(unittest.TestCase):
    def setUp(self):
        self.said = []
        quick = mock.patch.object(guard, "LOOK_EVERY", 0.02)
        quick.start()
        self.addCleanup(quick.stop)

    def make(self, jobs, memory, limit=None, folder=None, rate=1):
        return guard.Guard(jobs, limit, folder, self.said.append, memory, Clock(rate))


class Guarding(Quick):
    def most_at_once(self, watch, items, need):
        lock, now, most = threading.Lock(), [0], [0]

        def work(item):
            with lock:
                now[0] += 1
                most[0] = max(most[0], now[0])
            time.sleep(0.03)
            with lock:
                now[0] -= 1
            return item * 2

        got = dict(watch.each(items, need, work))
        self.assertEqual(got, {item: item * 2 for item in items})
        return most[0]

    def test_as_many_as_asked_when_there_is_room(self):
        watch = self.make(4, Memory(32 * GIB, 30 * GIB))
        self.assertEqual(self.most_at_once(watch, range(12), lambda _: GIB), 4)

    def test_fewer_while_a_file_says_so(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "jobs")
            with mock.patch.dict(os.environ, {guard.JOBS_FILE_ENV: path}):
                watch = self.make(4, Memory(16 * GIB, 12 * GIB))
            self.assertEqual(self.most_at_once(watch, range(12), lambda _: GIB), 4)
            for said, most in (("2", 2), ("9", 4), ("", 4)):
                with open(path, "w") as stream:
                    stream.write(said)
                self.assertEqual(self.most_at_once(watch, range(12), lambda _: GIB), most)

    def test_none_starts_at_zero_and_nothing_is_lost(self):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "jobs")

            def allow(number):
                with open(path, "w") as stream:
                    stream.write(str(number))

            allow(0)
            with mock.patch.dict(os.environ, {guard.JOBS_FILE_ENV: path}):
                watch = self.make(4, Memory(16 * GIB, 12 * GIB))
            started = []
            timer = threading.Timer(0.3, lambda: (self.assertEqual(started, []), allow(1)))
            timer.start()
            done = [item for item, _ in watch.each(range(5), lambda _: GIB, started.append)]
            timer.join()
            self.assertEqual(sorted(done), list(range(5)))

    def test_only_what_fits(self):
        # 8 GiB: 2 stay free, so 5 less 2 leaves room for three of 1 GiB.
        watch = self.make(8, Memory(8 * GIB, 5 * GIB))
        self.assertEqual(self.most_at_once(watch, range(9), lambda _: GIB), 3)

    def test_little_memory_is_one_at_a_time_and_not_no_limit(self):
        watch = self.make(8, Memory(4 * GIB, 1.5 * GIB))
        self.assertEqual(self.most_at_once(watch, range(5), lambda _: GIB), 1)

    def test_a_players_limit_is_the_most(self):
        watch = self.make(8, Memory(64 * GIB, 60 * GIB), limit=2 * GIB)
        self.assertEqual(self.most_at_once(watch, range(6), lambda _: GIB), 2)

    def test_a_players_limit_does_not_lift_the_room(self):
        watch = self.make(8, Memory(8 * GIB, 3 * GIB), limit=60 * GIB)
        self.assertEqual(self.most_at_once(watch, range(4), lambda _: GIB), 1)

    def test_a_small_one_runs_when_the_next_large_one_does_not_fit(self):
        watch = self.make(2, Memory(8 * GIB, 5 * GIB))
        order = []

        def work(item):
            order.append(item)
            time.sleep(0.05)
            return item

        need = {"large": 2 * GIB, "also large": 2 * GIB, "small": GIB // 2}
        self.assertEqual(len(list(watch.each(need, need.get, work))), 3)
        self.assertEqual(order, ["large", "small", "also large"])

    def test_unknown_memory_still_limits_the_programs(self):
        watch = self.make(2, lambda: None)
        self.assertEqual(self.most_at_once(watch, range(5), lambda _: 99 * GIB), 2)

    def test_pauses_and_goes_on(self):
        memory = Memory(8 * GIB, GIB // 2)
        watch = self.make(2, memory)
        threading.Timer(0.2, lambda: setattr(memory, "free", 6 * GIB)).start()
        self.assertEqual(self.most_at_once(watch, range(3), lambda _: GIB), 2)
        text = "\n".join(self.said)
        self.assertEqual(text.count("paused: this computer is short of memory"), 1)
        self.assertIn("goes on after a pause", text)

    def test_gives_up_after_the_longest_pause(self):
        watch = self.make(2, Memory(8 * GIB, GIB // 2), rate=20000)
        with self.assertRaisesRegex(guard.NoRoom, "what is finished is kept"):
            list(watch.each([1], lambda _: GIB, lambda item: item))

    def test_ends_the_largest_and_starts_it_again(self):
        memory = Memory(8 * GIB, 7 * GIB)
        watch = self.make(4, memory, rate=600)
        runs, asked = {}, {"a": 2 * GIB, "b": GIB}

        def work(item):
            runs[item] = runs.get(item, 0) + 1
            if item == "a" and runs[item] == 1:
                threading.Timer(0.2, lambda: setattr(memory, "free", GIB // 2)).start()
                try:
                    watch.run(SLEEP)
                finally:
                    memory.free = 7 * GIB
            return watch.run(QUICK).stdout.strip()

        self.assertEqual(dict(watch.each(asked, asked.get, work)), {"a": b"done", "b": b"done"})
        self.assertEqual(runs, {"a": 2, "b": 1})
        self.assertEqual((watch.stops, watch.jobs), (1, 2))

    def test_one_more_at_a_time_after_quiet_minutes(self):
        memory = Memory(8 * GIB, 7 * GIB)
        watch = self.make(4, memory, rate=600)  # two minutes in 0.2 s
        watch.jobs = 1
        most = self.most_at_once(watch, range(60), lambda _: GIB // 4)
        self.assertGreater(most, 1)
        said = [text for text in self.said if "at once again" in text]
        self.assertEqual(said, ["enough memory for 120 s: up to %d at once again" % n
                                for n in range(2, 2 + len(said))])
        self.assertLessEqual(watch.jobs, 4)

    def test_no_more_at_once_while_little_is_free(self):
        watch = self.make(4, Memory(8 * GIB, 1.9 * GIB), rate=6000)
        watch.jobs = 1
        self.assertEqual(self.most_at_once(watch, range(12), lambda _: GIB // 8), 1)
        self.assertEqual(watch.jobs, 1)

    def test_one_that_never_fits_ends_the_build(self):
        memory = Memory(8 * GIB, 7 * GIB)
        watch = self.make(1, memory, rate=6000)

        def work(_item):
            threading.Timer(0.05, lambda: setattr(memory, "free", 0)).start()
            try:
                watch.run(SLEEP)
            finally:
                memory.free = 7 * GIB

        with self.assertRaisesRegex(guard.NoRoom, "needs more memory than is free"):
            list(watch.each([1], lambda _: GIB, work))
        self.assertIn(watch.stops, range(4, 13))

    def test_stopped_alone_it_waits_longer_or_for_more_memory(self):
        """No try after try that must fail: the pauses double, and end at once
        when more is free than at the last start."""
        memory = Memory(8 * GIB, 3 * GIB)
        watch = self.make(1, memory)
        tries = []

        def work(_item):
            tries.append(memory.free)
            if memory.free < 6 * GIB:
                threading.Timer(0.05, lambda: setattr(memory, "free", 0)).start()
                threading.Timer(0.6, lambda: setattr(memory, "free", 6 * GIB)).start()
                try:
                    watch.run(SLEEP)
                finally:
                    memory.free = 3 * GIB
            return "done"

        started = time.monotonic()
        self.assertEqual(list(watch.each([1], lambda _: 5 * GIB // 2, work)), [(1, "done")])
        self.assertLess(time.monotonic() - started, 10)  # not the 60 s
        self.assertEqual(tries, [3 * GIB, 6 * GIB])
        self.assertIn("paused for 60 s at most: the next piece of work needs more memory than is "
                      "free (3.0 GiB). Close other programs", self.said)

    def test_no_wait_when_another_program_took_the_memory(self):
        memory = Memory(8 * GIB, 7 * GIB)
        watch = self.make(1, memory)
        runs = []

        def work(_item):
            runs.append(1)
            if len(runs) == 1:
                threading.Timer(0.05, lambda: setattr(memory, "free", 0)).start()
                try:
                    watch.run(SLEEP)
                finally:
                    memory.free = 6 * GIB
            return "done"

        started = time.monotonic()
        self.assertEqual(list(watch.each([1], lambda _: GIB, work)), [(1, "done")])
        self.assertLess(time.monotonic() - started, 10)
        # A pause while memory is short is right; the long wait would not be.
        self.assertNotIn("paused for", "\n".join(self.said))

    def test_smaller_ones_go_on_while_a_large_one_waits(self):
        memory = Memory(8 * GIB, 3 * GIB)
        watch = self.make(1, memory)
        order = []

        def work(item):
            order.append(item)
            if item == "large" and memory.free < 6 * GIB:
                threading.Timer(0.05, lambda: setattr(memory, "free", 0)).start()
                try:
                    watch.run(SLEEP)
                finally:
                    memory.free = 3 * GIB
            if item == "small":
                memory.free = 6 * GIB
            return item

        need = {"large": GIB, "small": GIB // 4}
        self.assertEqual(len(list(watch.each(need, need.get, work))), 2)
        self.assertEqual(order, ["large", "small", "large"])

    @unittest.skipIf(os.name == "nt", "signals")
    def test_killed_by_the_system_is_not_a_failure(self):
        watch = self.make(2, Memory(8 * GIB, 7 * GIB), rate=6000)
        runs = []

        def work(_item):
            runs.append(1)
            if len(runs) == 1:
                watch.run([sys.executable, "-c", "import os; os.kill(os.getpid(), 9)"])
            return watch.run(QUICK).returncode

        self.assertEqual(list(watch.each([1], lambda _: GIB, work)), [(1, 0)])
        self.assertEqual(len(runs), 2)

    def test_a_full_drive_ends_it(self):
        with tempfile.TemporaryDirectory() as folder:
            watch = self.make(2, Memory(8 * GIB, 7 * GIB), folder=folder)
            full = mock.Mock(free=guard.DRIVE_ROOM - 1)
            with mock.patch.object(guard.shutil, "disk_usage", return_value=full):
                with self.assertRaisesRegex(guard.NoRoom, "drive is nearly full"):
                    list(watch.each([1], lambda _: GIB, lambda item: item))

    def test_an_error_ends_the_others(self):
        watch = self.make(2, Memory(8 * GIB, 7 * GIB))

        def work(item):
            if item == "bad":
                time.sleep(0.2)
                raise ValueError("bad")
            return watch.run(SLEEP)

        started = time.monotonic()
        with self.assertRaises(ValueError):
            list(watch.each(["long", "bad"], lambda _: GIB, work))
        self.assertLess(time.monotonic() - started, 10)

    def test_jobs_for_threads(self):
        self.assertEqual([guard.default_jobs(n) for n in (1, 2, 4, 6, 8, 16)],
                         [1, 1, 3, 4, 6, 14])

    def test_compilers_fit_into_memory(self):
        self.assertEqual([guard.build_jobs(4, free) for free in (0, 2 * GIB, 64 * GIB)], [1, 2, 4])

    def test_this_computer(self):
        total, free = guard.memory()
        self.assertTrue(0 < free <= total)


class Asking(Quick):
    """Programs that stay open."""
    TALKER = [sys.executable, "-uc", "for l in iter(input, 'end'): print(l * 2)"]

    def start(self, argv=None):
        program = subprocess.Popen(argv or self.TALKER, stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE)
        self.addCleanup(self.end, program)
        return program

    @staticmethod
    def end(program):
        program.kill()
        program.wait()
        program.stdout.close()
        with contextlib.suppress(OSError):
            program.stdin.close()

    @staticmethod
    def talk(program):
        program.stdin.write(b"ab\n")
        program.stdin.flush()
        line = program.stdout.readline()
        if not line:
            raise EOFError
        return line.strip()

    def test_answers_and_death(self):
        watch = self.make(1, Memory(16 * GIB, 12 * GIB))
        program = self.start()
        self.assertEqual([watch.ask(program, self.talk, 20) for _ in range(3)], [b"abab"] * 3)
        program.kill()
        program.wait()
        self.assertIsNone(watch.ask(program, self.talk))

    def test_too_slow(self):
        watch = self.make(1, Memory(16 * GIB, 12 * GIB))
        with self.assertRaises(subprocess.TimeoutExpired):
            watch.ask(self.start(SLEEP), self.talk, 0.2)

    def test_stopped_for_memory_and_again(self):
        memory = Memory(16 * GIB, 12 * GIB)
        watch = self.make(1, memory, rate=1000)
        tries = []

        def work(item):
            tries.append(item)
            if len(tries) == 1:
                memory.free = GIB
                try:
                    return watch.ask(self.start(SLEEP), self.talk)
                finally:
                    memory.free = 12 * GIB
            return watch.ask(self.start(), self.talk)

        self.assertEqual(list(watch.each(["one"], lambda _: GIB, work)), [("one", b"abab")])
        self.assertEqual((len(tries), watch.stops), (2, 1))


if __name__ == "__main__":
    unittest.main()
