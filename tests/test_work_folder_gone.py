"""After the work folder is deleted, packs copied to the console before are
not shown as broken: the console keeps them (Reddit, PKP1.2.2)."""
import importlib.util
import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("o2n_engine", ROOT / "tools/engine/o2n_engine.py")
eng = importlib.util.module_from_spec(spec)
spec.loader.exec_module(eng)


class WorkFolderGone(unittest.TestCase):
    def run_with(self, copied):
        with tempfile.TemporaryDirectory() as td:
            gone = os.path.join(td, "work", "gone.pack")
            info = {"local": {"shader_pack": gone, "movie_pack": gone}}
            with mock.patch.object(eng, "profile_dir", lambda folder: td):
                if copied:
                    eng.write_copied("g", {"pack": [gone], "movies": [gone, [1, 1]]},
                                     ("pack", "movies"))
                return eng.pack_state(info, "g"), eng.movies_kept_on_console(info, "g")

    def test_copied_before_counts_as_on_the_console(self):
        (ok, detail, _f), movies = self.run_with(True)
        self.assertTrue(ok)
        self.assertIn("your Switch has the shader pack", detail)
        self.assertTrue(movies)

    def test_never_copied_still_says_it_is_missing(self):
        (ok, detail, _f), movies = self.run_with(False)
        self.assertFalse(ok)
        self.assertIn("is not there", detail)
        self.assertFalse(movies)


if __name__ == "__main__":
    unittest.main()
