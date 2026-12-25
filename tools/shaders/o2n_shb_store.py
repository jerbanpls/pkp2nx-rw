# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Where a shader build keeps its shaders: sixteen SQLite files in
<work>/store, by the first digit of the shader's key. One file for each
shader's each step was half a million small files, which take several times
their size on a drive with large blocks (exFAT); one file for all would pass
the 4 GiB that FAT32 can hold.

usage: o2n_shb_store.py --unpack <work dir>
  writes the small files again (glsl/, dksh/, comp/) and removes the store, for
  a version of the app from before it. The next build with this one takes
  them up again."""
import contextlib
import errno
import os
import re
import shutil
import sqlite3
import sys
import threading

FOLDER = "store"
PICK_NAME = "pick.txt"  # in a second version: the keys whose modules are taken
DIGITS = "0123456789abcdef"
KEY = re.compile("[0-9a-f]{16}")  # a shader's name
# What is kept of a shader: its GLSL (gzipped), the translator's bindings, the
# module uam made of it, and how that compile went.
GLSL, NOTE, MODULE, RESULT = range(4)
# The small files each was before, the packed GLSL ahead of the plain one.
LOOSE = {("glsl", ".glsl.gz"): GLSL, ("glsl", ".json"): NOTE,
         ("dksh", ".dksh"): MODULE, ("comp", ".json"): RESULT}
PLAIN = ("glsl", ".glsl")
LOOSE_FOLDERS = ("glsl", "dksh", "comp")
CARRY = 500      # shaders to a step of carry_over()
FLUSH_EVERY = 2  # seconds of work a power cut may cost

_TABLE = ("create table if not exists item (id integer primary key, key text not null, "
          "kind integer not null, data blob not null, unique (key, kind))")
_PUT = ("insert into item (key, kind, data) values (?, ?, ?) "
        "on conflict (key, kind) do update set data = excluded.data")


class _File:
    """One SQLite file. It is made by the first write; until then it is empty."""

    def __init__(self, path):
        self.path = path
        self.lock = threading.Lock()
        self.base = None
        self.dirty = False
        # Why it failed: SQLite has then undone the changes since the last
        # flush, so nothing after it may pass for written.
        self.failed = None

    @contextlib.contextmanager
    def _open(self, make=False):
        """The connection, held for one use; None for a file not there."""
        with self.lock:
            if self.failed:
                raise self.failed
            try:
                if self.base is None and (make or os.path.exists(self.path)):
                    os.makedirs(os.path.dirname(self.path), exist_ok=True)
                    base = sqlite3.connect(self.path, timeout=30, isolation_level=None,
                                           check_same_thread=False)
                    try:
                        # A rollback journal: works on every drive, and a build
                        # that stops at any point leaves the last whole state.
                        base.execute("pragma journal_mode = truncate")
                        base.execute("pragma synchronous = full")
                        base.execute(_TABLE)
                    except BaseException:
                        base.close()
                        raise
                    self.base = base
                yield self.base
            except (sqlite3.DatabaseError, OSError) as error:
                self.failed = SystemExit("o2n_shbuild: %s: %s" % (self.path, _advice(error)))
                raise self.failed from error

    def rows(self, query, values):
        with self._open() as base:
            return base.execute(query, values).fetchall() if base else []

    def change(self, key, items, drop):
        with self._open(make=bool(items)) as base:
            if base is None:
                return
            if not self.dirty:
                base.execute("begin immediate")
                self.dirty = True
            for kind in drop:
                base.execute("delete from item where key = ? and kind = ?", (key, kind))
            for kind, data in items.items():
                base.execute(_PUT, (key, kind, data))

    def flush(self):
        with self._open() as base:
            if self.dirty:
                base.execute("commit")
                self.dirty = False

    def close(self):
        try:
            self.flush()
        finally:
            with self.lock:
                if self.base is not None:
                    self.base.close()
                    self.base = None


def _advice(error):
    text = getattr(error, "strerror", None) or str(error)
    if "full" in text or getattr(error, "errno", None) == errno.ENOSPC:
        return "%s. Free some room and start again: finished shaders are kept" % text
    if isinstance(error, (sqlite3.OperationalError, OSError)):
        return text
    return "%s. If this stays, delete that file: its shaders are built again" % text


class Store:
    """The shaders of one work folder; any thread may call it. What put() and
    drop() change is on the drive within FLUSH_EVERY seconds, or after
    flush(); one call's changes get there together or not at all."""

    def __init__(self, work):
        self.work = work
        self.folder = os.path.join(work, FOLDER)
        self._files = {d: _File(os.path.join(self.folder, d + ".db")) for d in DIGITS}
        self._stop = threading.Event()
        self._clock = None
        self._clock_lock = threading.Lock()
        self._failed = None

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def _tick(self):
        while not self._stop.wait(FLUSH_EVERY):
            try:
                self.flush()
            except SystemExit as error:
                self._failed = error
                return

    def get(self, key, kind):
        """The bytes kept for a shader, or None."""
        rows = self._files[key[0]].rows(
            "select data from item where key = ? and kind = ?", (key, kind))
        return rows[0][0] if rows else None

    def has(self, key, kind):
        return bool(self._files[key[0]].rows(
            "select 1 from item where key = ? and kind = ?", (key, kind)))

    def keys(self, kind):
        """The keys of all shaders with that kind, sorted."""
        return [key for digit in DIGITS for (key,) in self._files[digit].rows(
            "select key from item where kind = ? order by key", (kind,))]

    def put(self, key, items, drop=()):
        """Keeps {kind: bytes} of a shader and forgets the kinds of drop."""
        if self._failed:
            raise self._failed
        with self._clock_lock:
            if self._clock is None:
                self._clock = threading.Thread(target=self._tick, daemon=True)
                self._clock.start()
        self._files[key[0]].change(key, items, drop)

    def drop(self, key, *kinds):
        self.put(key, {}, kinds)

    def flush(self):
        for file in self._files.values():
            file.flush()

    def close(self):
        self._stop.set()
        if self._clock is not None:
            self._clock.join()
        failed = None
        for file in self._files.values():
            try:
                file.close()
            except SystemExit as error:
                failed = failed or error
        if failed:
            raise failed


# --- the small files of builds from before the store --------------------------

def _loose_files(work):
    """{key: [(kind or None for plain GLSL, path)]} of the small files there."""
    found = {}
    for folder in LOOSE_FOLDERS:
        try:
            names = os.listdir(os.path.join(work, folder))
        except OSError:
            continue
        for name in names:
            key, ending = name[:16], name[16:]
            kind = LOOSE.get((folder, ending))
            if KEY.fullmatch(key) and (kind is not None or (folder, ending) == PLAIN):
                found.setdefault(key, []).append((kind, os.path.join(work, folder, name)))
    return found


def _read_loose(files, pack_glsl):
    """{kind: bytes} of a shader's small files. A file a stopping machine left
    empty counts as missing; without its GLSL a shader's bindings are of no use."""
    items, empty = {}, set()
    for kind, path in sorted(files, key=lambda file: file[0] is None):
        with open(path, "rb") as stream:
            data = stream.read()
        if kind is None:
            if GLSL in items:
                continue
            kind, data = GLSL, data and pack_glsl(data)
        if data:
            items[kind] = data
        else:
            empty.add(kind)
    if GLSL in empty and GLSL not in items:
        items.pop(NOTE, None)
    return items


def carry_over(store, pack_glsl, say):
    """Takes the small files of an earlier version into the store, some
    shaders at a time: those are on the drive in the store before their files
    are deleted, so it can stop anywhere, and wants little room. A small file
    counts before what the store has: an earlier version wrote it since."""
    loose = _loose_files(store.work)
    keys = sorted(loose)
    for start in range(0, len(keys), CARRY):
        some = keys[start:start + CARRY]
        for key in some:
            items = _read_loose(loose[key], pack_glsl)
            if items:
                store.put(key, items)
        store.flush()
        for key in some:
            for _kind, path in loose[key]:
                os.unlink(path)
        say(min(start + CARRY, len(keys)), len(keys))
    for folder in LOOSE_FOLDERS:
        path = os.path.join(store.work, folder)
        if os.path.isdir(path):
            for name in os.listdir(path):
                if name.endswith(".tmp"):  # half written when a build stopped
                    os.unlink(os.path.join(path, name))
            with contextlib.suppress(OSError):  # somebody's own file in it
                os.rmdir(path)
    return len(keys)


def unpack(work):
    """The other way round; the number of files written."""
    count = 0
    with Store(work) as store:
        for folder in LOOSE_FOLDERS:
            os.makedirs(os.path.join(work, folder), exist_ok=True)
        for (folder, ending), kind in LOOSE.items():
            for key in store.keys(kind):
                with open(os.path.join(work, folder, key + ending), "wb") as out:
                    out.write(store.get(key, kind))
                count += 1
    if hasattr(os, "sync"):
        os.sync()
    shutil.rmtree(store.folder, ignore_errors=True)
    return count


def main(argv):
    if len(argv) != 2 or argv[0] != "--unpack" or not os.path.isdir(argv[1]):
        sys.exit(__doc__)
    for work in (argv[1], os.path.join(argv[1], "b")):
        if os.path.isdir(os.path.join(work, FOLDER)):
            print("%s: %d files written" % (work, unpack(work)))


if __name__ == "__main__":
    main(sys.argv[1:])
