# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The movie pack maker's own parts (tools/host/o2n_movies.py): the padded WebM,
the pack's table and the check of a pack. No ffmpeg, made-up bytes only."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/host"))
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


if __name__ == "__main__":
    unittest.main()
