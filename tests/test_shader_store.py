# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The store of a shader build (tools/shaders/o2n_shb_store.py): what is lost
when it is killed, and the carry-over of an earlier version's small files,
stopped at each point. No game data."""
import concurrent.futures as cf
import errno
import gzip
import os
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

SHADERS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                       "tools", "shaders")
sys.path.insert(0, SHADERS)
import o2n_shb_store as st  # noqa: E402
from o2n_shb_files import pack_glsl  # noqa: E402

WRITER = """
import sys, time
sys.path.insert(0, sys.argv[1])
from o2n_shb_store import MODULE, RESULT, Store
store = Store(sys.argv[2])
for n in range(10 ** 9):
    store.put("%016x" % (n * 0x9E3779B97F4A7C15 % 2 ** 64), {MODULE: b"m" * 5000, RESULT: b"r"})
    print(time.time(), flush=True)
    time.sleep(0.001)
"""


class Stopped(BaseException):
    pass


def key(n):
    return "%016x" % (n * 0x0123456789ABCDEF % 2 ** 64)


class StoreTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.work = temp.name

    def test_put_get_drop(self):
        with st.Store(self.work) as store:
            self.assertIsNone(store.get(key(1), st.GLSL))
            self.assertFalse(os.path.exists(store.folder), "reading makes no files")
            store.put(key(1), {st.GLSL: b"a", st.MODULE: b"b"})
            store.put(key(1), {st.GLSL: b"c"}, drop=(st.MODULE,))
            self.assertEqual(store.get(key(1), st.GLSL), b"c")
            self.assertFalse(store.has(key(1), st.MODULE))
        with st.Store(self.work) as store:
            self.assertEqual(store.keys(st.GLSL), [key(1)])

    def test_many_threads(self):
        with st.Store(self.work) as store:
            def one(n):
                store.put(key(n), {st.MODULE: b"%d" % n})
                return store.get(key(n), st.MODULE)
            with cf.ThreadPoolExecutor(8) as pool:
                self.assertEqual(list(pool.map(one, range(2000))), [b"%d" % n for n in range(2000)])
        with st.Store(self.work) as store:
            self.assertEqual(len(store.keys(st.MODULE)), 2000)
            self.assertEqual(store.keys(st.MODULE), sorted(key(n) for n in range(2000)))

    def test_killed_while_writing(self):
        writer = subprocess.Popen([sys.executable, "-c", WRITER, SHADERS, self.work],
                                  stdout=subprocess.PIPE, text=True)
        time.sleep(3 * st.FLUSH_EVERY)
        writer.send_signal(getattr(signal, "SIGKILL", signal.SIGTERM))
        times = [float(line) for line in writer.communicate()[0].splitlines()]
        with st.Store(self.work) as store:
            modules = store.keys(st.MODULE)
            self.assertEqual(modules, store.keys(st.RESULT), "both of a shader or none")
        lost = len(times) - len(modules)
        late = sum(t > times[-1] - st.FLUSH_EVERY - 1 for t in times)
        self.assertGreater(len(modules), 0)
        self.assertLessEqual(lost, late)

    # --- the carry-over ---

    def small_files(self, count=1200):
        want = {}
        for folder in st.LOOSE_FOLDERS:
            os.mkdir(os.path.join(self.work, folder))
        for n in range(count):
            want[key(n)] = {}
            for (folder, ending), kind in st.LOOSE.items():
                data = gzip.compress(b"%d" % n, mtime=0) if kind == st.GLSL else \
                    b"%d %d" % (kind, n)
                want[key(n)][kind] = data
                self.write(folder, key(n) + ending, data)
        return want

    def write(self, folder, name, data):
        with open(os.path.join(self.work, folder, name), "wb") as out:
            out.write(data)

    def carry(self):
        with st.Store(self.work) as store:
            return st.carry_over(store, pack_glsl, lambda count, total: None)

    def stored(self):
        with st.Store(self.work) as store:
            return {k: {kind: store.get(k, kind) for kind in range(4) if store.has(k, kind)}
                    for k in store.keys(st.MODULE)}

    def everywhere(self):
        """What the store and the small files have together."""
        both = self.stored()
        for k, files in st._loose_files(self.work).items():
            both.setdefault(k, {}).update(st._read_loose(files, pack_glsl))
        return both

    def test_carry_over(self):
        want = self.small_files()
        self.write("comp", key(3) + ".json.tmp", b"half")
        self.assertEqual(self.carry(), 1200)
        self.assertEqual(self.stored(), want)
        self.assertEqual(os.listdir(self.work), [st.FOLDER])
        self.assertEqual(self.carry(), 0)

    def test_stopped_anywhere_loses_nothing(self):
        want = self.small_files()
        real = {"put": st.Store.put, "flush": st.Store.flush, "unlink": os.unlink}
        for name, after in (("put", 1), ("put", 700), ("flush", 1), ("flush", 2),
                            ("unlink", 1), ("unlink", 600)):
            calls = [0]

            def stop(*args, name=name, after=after, calls=calls, **more):
                calls[0] += 1
                if calls[0] == after:
                    raise Stopped
                return real[name](*args, **more)

            where = st.os if name == "unlink" else st.Store
            with mock.patch.object(where, name, stop), self.assertRaises(Stopped):
                # As a kill does it: nothing is written out on the way.
                store = st.Store(self.work)
                try:
                    st.carry_over(store, pack_glsl, lambda count, total: None)
                finally:
                    store._stop.set()
                    for file in store._files.values():
                        if file.base:
                            file.base.close()
            self.assertEqual(self.everywhere(), want, (name, after))
        self.carry()
        self.assertEqual(self.stored(), want)

    def test_full_drive_keeps_the_files(self):
        want = self.small_files(600)
        real = st._File.change

        def full(file, *args):
            real(file, *args)
            file.base.execute("pragma max_page_count = 5")

        with mock.patch.object(st._File, "change", full), \
                self.assertRaisesRegex(SystemExit, "Free some room"):
            store = st.Store(self.work)
            st.carry_over(store, pack_glsl, lambda count, total: None)
        store._stop.set()
        for file in store._files.values():
            if file.base:
                file.base.close()
        self.assertEqual(self.everywhere(), want)
        self.carry()
        self.assertEqual(self.stored(), want)

    def test_no_room_for_the_folder_says_so(self):
        with mock.patch.object(st.os, "makedirs", side_effect=OSError(
                errno.ENOSPC, "No space left on device")), \
                self.assertRaisesRegex(SystemExit, "No space left on device. Free some room"):
            st.Store(self.work).put("0" * 16, {st.NOTE: b"x"})

    def test_full_file_stays_failed(self):
        key, room = "0" * 16, os.urandom(200000)
        store = st.Store(self.work)
        store.put(key, {st.NOTE: b"kept"})
        store.flush()
        with store._files["0"]._open() as base:
            base.execute("pragma max_page_count = 20")
        for step in (lambda: store.put(key, {st.MODULE: room}), store.flush, store.close):
            with self.assertRaisesRegex(SystemExit, "full. Free some room"):
                step()
        with st.Store(self.work) as again:
            self.assertEqual(again.get(key, st.NOTE), b"kept")
            self.assertFalse(again.has(key, st.MODULE))

    def test_small_files_written_since_count(self):
        self.small_files(5)
        self.carry()
        os.mkdir(os.path.join(self.work, "dksh"))
        self.write("dksh", key(2) + ".dksh", b"newer")
        self.carry()
        self.assertEqual(self.stored()[key(2)][st.MODULE], b"newer")

    def test_empty_and_plain_files_and_strangers(self):
        self.small_files(3)
        self.write("glsl", key(0) + ".glsl.gz", b"")
        os.unlink(os.path.join(self.work, "glsl", key(1) + ".glsl.gz"))
        self.write("glsl", key(1) + ".glsl", b"plain")
        self.write("comp", "my notes.txt", b"mine")
        self.carry()
        have = self.stored()
        self.assertEqual(sorted(have[key(0)]), [st.MODULE, st.RESULT], "translated again")
        self.assertEqual(gzip.decompress(have[key(1)][st.GLSL]), b"plain")
        self.assertEqual(os.listdir(os.path.join(self.work, "comp")), ["my notes.txt"])

    def test_damaged_file_names_itself(self):
        self.small_files(5)
        self.carry()
        with open(os.path.join(self.work, st.FOLDER, "0.db"), "r+b") as out:
            out.write(b"x" * 4096)
        with self.assertRaisesRegex(SystemExit, "0.db.*delete that file"):
            self.stored()


if __name__ == "__main__":
    unittest.main()
