#!/usr/bin/env python3
"""Host test: the title step warns when no icon is chosen (PKP2NX brings no
cover art, so such a title shows a grey "?" on the home screen)."""
from pathlib import Path
import importlib.util
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("o2n_engine", ROOT / "tools/engine/o2n_engine.py")
eng = importlib.util.module_from_spec(spec)
sys.argv, argv = [str(ROOT / "tools/engine/o2n_engine.py")], sys.argv
spec.loader.exec_module(eng)
sys.argv = argv


class IconLineTests(unittest.TestCase):
    def test_chosen_icon_is_named(self):
        self.assertEqual(eng.icon_line("/x/pokopia-0123456789abcdef.jpg"),
                         "\nIcon: /x/pokopia-0123456789abcdef.jpg")

    def test_no_icon_warns_about_the_grey_question_mark(self):
        line = eng.icon_line("")
        self.assertTrue(line.startswith("\nNo icon chosen"))
        self.assertIn('grey "?"', line)
        self.assertNotIn("Icon:", line)


if __name__ == "__main__":
    unittest.main()
