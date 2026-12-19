#!/usr/bin/env python3
"""Host tests for the desktop engine's count of what a copy puts on the console."""
from pathlib import Path
import importlib.util
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("o2n_engine", ROOT / "tools/engine/o2n_engine.py")
eng = importlib.util.module_from_spec(spec)
sys.argv, argv = [str(ROOT / "tools/engine/o2n_engine.py")], sys.argv
spec.loader.exec_module(eng)
sys.argv = argv


class PartBytesTests(unittest.TestCase):
    def test_each_part_from_its_stamp(self):
        self.assertEqual(eng.part_bytes("title", [1500000, 7]), 1500000)
        self.assertEqual(eng.part_bytes("code", [["version", 3], ["main", 300, 1],
                                                 ["rtld", 20, 1]]), 320)
        self.assertEqual(eng.part_bytes("ini", "ab12"), 0)
        self.assertEqual(eng.part_bytes("pack", ["/x/shaders.pack", [1000, 1], [500, 2], None]),
                         1500)
        self.assertEqual(eng.part_bytes("movies", ["/x/movies.pack", [4096, 1]]), 4096)
        self.assertIsNone(eng.part_bytes("title", None))

    def test_romfs_counts_the_folder_and_addons(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "a").mkdir()
            (Path(td) / "a/b.bin").write_bytes(b"x" * 3000)
            (Path(td) / "c.bin").write_bytes(b"y" * 1000)
            self.assertEqual(eng.part_bytes("romfs", td), 4000)
            aoc = [["0100000000001001", [["d.bin", [250, 1]], ["e.bin", [50, 1]]]]]
            self.assertEqual(eng.part_bytes("romfs", [td, aoc]), 4300)

    def test_card_bytes_sums_copied_and_changed_only(self):
        parts = [{"status": "copied", "bytes": 10}, {"status": "changed", "bytes": 5},
                 {"status": "never", "bytes": None}, {"status": "missing", "bytes": None}]
        self.assertEqual(eng.card_bytes(parts), [15, True])
        parts.append({"status": "copied", "bytes": None})
        self.assertEqual(eng.card_bytes(parts), [15, False])
        self.assertEqual(eng.card_bytes([]), [0, True])


class RomfsWithAddonsTests(unittest.TestCase):
    """Game data with DLC: the stamp copy_now makes holds tuples, the record
    saved as JSON holds lists. Reddit report, PKP1.2.1: "Changed since the
    copy" stayed after every copy."""

    def test_saved_record_with_addons_counts_as_copied(self):
        with tempfile.TemporaryDirectory() as td:
            romfs = Path(td, "romfs")
            romfs.mkdir()
            (romfs / "a.bin").write_bytes(b"x" * 100)
            aoc = [["0100000000001001", [("d.bin", [250, 1]), ("e.bin", [50, 2])]]]
            now = {"title": [2048, 1], "code": None, "ini": "h",
                   "romfs": [str(romfs), aoc], "pack": None, "movies": None}
            with mock.patch.object(eng, "profile_dir", lambda folder: td):
                eng.write_copied("g", now, ("title", "ini", "romfs"))
                parts = {p["id"]: p for p in eng.copy_state({}, "g", now=now)}
            self.assertEqual(parts["romfs"]["status"], "copied")
            self.assertEqual(parts["romfs"]["bytes"], 400)
            self.assertEqual(parts["title"]["status"], "copied")

    def test_changed_addon_file_still_counts_as_changed(self):
        with tempfile.TemporaryDirectory() as td:
            romfs = Path(td, "romfs")
            romfs.mkdir()
            aoc = [["0100000000001001", [("d.bin", [250, 1])]]]
            now = {"title": None, "code": None, "ini": "h",
                   "romfs": [str(romfs), aoc], "pack": None, "movies": None}
            with mock.patch.object(eng, "profile_dir", lambda folder: td):
                eng.write_copied("g", now, ("romfs",))
                now["romfs"] = [str(romfs), [["0100000000001001", [("d.bin", [251, 3])]]]]
                parts = {p["id"]: p for p in eng.copy_state({}, "g", now=now)}
            self.assertEqual(parts["romfs"]["status"], "changed")


class RecordTests(unittest.TestCase):
    def test_write_copied_keeps_size_and_old_records_get_one(self):
        with tempfile.TemporaryDirectory() as td:
            with mock.patch.object(eng, "profile_dir", lambda folder: td):
                now = {"title": [2048, 1], "ini": "h"}
                eng.write_copied("g", now, ("title", "ini"))
                doc = json.loads(Path(td, eng.COPIED_NAME).read_text())
                self.assertEqual(doc["parts"]["title"]["bytes"], 2048)
                self.assertEqual(doc["parts"]["ini"]["bytes"], 0)
                # A record from before sizes were kept: filled in when the
                # part is still the same as here.
                del doc["parts"]["title"]["bytes"]
                Path(td, eng.COPIED_NAME).write_text(json.dumps(doc))
                sd = mock.Mock(MODULES=["main"])
                with mock.patch.object(eng, "script", lambda *a: sd):
                    full = dict(now, code=None, romfs=None, pack=None, movies=None)
                    parts = eng.copy_state({}, "g", full)
                title = next(p for p in parts if p["id"] == "title")
                self.assertEqual((title["status"], title["bytes"]), ("copied", 2048))
                doc = json.loads(Path(td, eng.COPIED_NAME).read_text())
                self.assertEqual(doc["parts"]["title"]["bytes"], 2048)
                self.assertEqual(eng.card_bytes(parts), [2048, True])


if __name__ == "__main__":
    unittest.main()
