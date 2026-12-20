"""A movie pack that is still chosen but whose file is gone from this PC (a
deleted work folder) stays on the console: Copy what changed must not take
it off the card. Only a pack the player stopped choosing goes. Reddit
report, PKP1.2.2: a player deleted the work folder and rebuilt the title."""
import importlib.util
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("o2n_engine", ROOT / "tools/engine/o2n_engine.py")
eng = importlib.util.module_from_spec(spec)
spec.loader.exec_module(eng)


class MoviePackKept(unittest.TestCase):
    def state(self, local):
        with tempfile.TemporaryDirectory() as td:
            copied = {"title": [2048, 1], "code": None, "ini": "h", "romfs": None,
                      "pack": None, "movies": ["/work/movies.pack", [10, 1]]}
            now = dict(copied, movies=None)  # the pack file is gone now
            with mock.patch.object(eng, "profile_dir", lambda folder: td):
                eng.write_copied("g", copied, ("title", "ini", "movies"))
                parts = eng.copy_state({"local": local}, "g", now=now)
            return {p["id"]: p["status"] for p in parts}, eng.changed_pushes(parts)

    def test_chosen_pack_missing_here_stays_on_the_console(self):
        st, todo = self.state({"movie_pack": "/work/movies.pack"})
        self.assertEqual(st["movies"], "missing")
        self.assertNotIn("unmovies", todo)

    def test_pack_no_longer_chosen_comes_off(self):
        st, todo = self.state({"movie_pack": ""})
        self.assertEqual(st["movies"], "removed")
        self.assertIn("unmovies", todo)


if __name__ == "__main__":
    unittest.main()
