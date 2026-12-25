# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The movie pack maker's own parts (tools/host/o2n_movies.py): the padded WebM,
the pack's table and the check of a pack. No ffmpeg, made-up bytes only."""
import contextlib
import io
from pathlib import Path
import sys
import tempfile
import types
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools/host"), str(ROOT / "tools/engine")]
import engine_movies  # noqa: E402
import o2n_movies as movies  # noqa: E402


def webm(payload):
    size = (1 << 56 | len(payload)).to_bytes(8, "big")
    return movies.EBML + b"\x81\x00" + movies.SEGMENT + size + payload


class Pack(unittest.TestCase):
    def test_fill(self):
        new = webm(b"v" * 40)
        out = movies.fill_to(new, 4096)
        self.assertEqual(len(out) % 16, 0)
        segment = movies.segment(out)
        self.assertEqual(segment.start + segment.size, 4096)
        self.assertTrue(out.startswith(movies.VOID, len(new)))
        with self.assertRaises(movies.Error):
            movies.fill_to(new, len(new) + 16)

    def test_pack_and_check(self):
        with tempfile.TemporaryDirectory() as temp:
            rom = Path(temp)
            (rom / "a.webm").write_bytes(b"old movie" * 100)
            one = movies.Range("a.webm", 900, 0, 21, movies.fnv64((b"old movie" * 100)[:21]))
            ranges = [(one, b"new" * 7)]
            pack = str(rom / "movies.pack")
            movies.replace_with(pack, movies.pack_pieces(ranges))
            found, = movies.packed_ranges(pack)
            self.assertEqual(found._replace(place=0), one)
            self.assertEqual(movies.read_at(pack, found.place, 99), b"new" * 7)
            wanted = [movies.Movie(n, n, 900, 0, 900) for n in ("a.webm", "b.webm")]
            report = movies.check_pack(temp, wanted, pack)
            self.assertEqual((report["missing"], report["stale"]), (["b.webm"], []))
            with self.assertRaises(movies.Error):
                movies.pack_pieces(ranges + ranges)


class Reasons(unittest.TestCase):
    """What the player reads when a re-encode stops."""

    def test_a_kept_movie_is_no_error(self):
        kept, new = (types.SimpleNamespace(path=name, size=9) for name in ("a.webm", "b.webm"))
        args = types.SimpleNamespace(remote=None, guard=types.SimpleNamespace(
            each=lambda items, need, work: [(item, movies.Error("broken")) for item in items]))
        out = io.StringIO()
        with mock.patch.object(movies, "is_encoded", lambda a, movie, *paths: movie is kept), \
                contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            self.assertEqual(movies.encode_all(args, [kept, new], lambda movie: ()), 1)
        run = engine_movies._Encoding()
        with mock.patch.object(engine_movies.core, "emit", lambda *a, **k: None):
            for line in out.getvalue().splitlines():
                run.read(line)
        self.assertEqual((run.done, run.error), (1, "b.webm: broken"))

    def test_a_full_drive_is_said_and_no_half_file_stays(self):
        def pieces():
            yield b"half"
            raise OSError(movies.errno.ENOSPC, "No space left on device")

        out = io.StringIO()
        with tempfile.TemporaryDirectory() as temp:
            with mock.patch.object(movies, "main", lambda: movies.replace_with(
                    str(Path(temp, "a")), pieces())), contextlib.redirect_stderr(out):
                self.assertEqual(movies.main_or_reason(), 1)
            self.assertEqual(list(Path(temp).iterdir()), [])
        self.assertIn("o2n_movies: the drive is full", out.getvalue())

    def test_room_for_the_originals_is_looked_at_first(self):
        args, free = types.SimpleNamespace(work="."), types.SimpleNamespace(free=2 * movies.GIB)
        with mock.patch.object(movies.shutil, "disk_usage", lambda path: free):
            movies.check_room(args, [types.SimpleNamespace(size=movies.GIB)])
            with self.assertRaises(movies.NoRoom):
                movies.check_room(args, [types.SimpleNamespace(size=movies.GIB + 1)])


if __name__ == "__main__":
    unittest.main()
