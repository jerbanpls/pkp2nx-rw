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

    def test_removed_icon_warns_even_with_a_dump_icon(self):
        self.assertTrue(eng.icon_line("none", "/d/icon.jpg").startswith("\nNo icon chosen"))

    def test_dump_icon_is_named_instead_of_the_warning(self):
        line = eng.icon_line("", "/d/icon.jpg")
        self.assertEqual(line, "\nIcon: your dump's own, taken when you build (/d/icon.jpg)")
        self.assertEqual(eng.icon_line("/mine.jpg", "/d/icon.jpg"), "\nIcon: /mine.jpg")


def jpeg(w=256, h=256):
    """Just enough of a baseline JPEG for icon_problem (a frame header)."""
    import struct
    return (b"\xff\xd8\xff\xc0" + struct.pack(">HBHHB", 17, 8, h, w, 3) + b"\x01\x22\x00" * 3 +
            b"\xff\xd9")


class DumpIconTests(unittest.TestCase):
    def setUp(self):
        import tempfile
        spec = importlib.util.spec_from_file_location("pack_game", ROOT / "scripts/pack-game.py")
        self.pg = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.pg)
        self.td = tempfile.TemporaryDirectory()
        self.root = Path(self.td.name)

    def tearDown(self):
        self.td.cleanup()

    def test_icon_beside_a_plain_exefs(self):
        (self.root / "exefs").mkdir()
        (self.root / "romfs").mkdir()
        (self.root / "icon.jpg").write_bytes(jpeg())
        exefs = str(self.root / "exefs")
        self.assertEqual(self.pg.dump_icon(exefs), str(self.root / "icon.jpg"))
        self.assertEqual(eng.dump_icon(exefs), str(self.root / "icon.jpg"))

    def test_icon_in_the_dump_folder_of_an_update(self):
        exefs = self.root / "updates" / "3" / "exefs"
        exefs.mkdir(parents=True)
        (self.root / "icon.jpg").write_bytes(jpeg())
        self.assertEqual(self.pg.dump_icon(str(exefs)), str(self.root / "icon.jpg"))
        self.assertEqual(eng.dump_icon(str(exefs)), str(self.root / "icon.jpg"))

    def test_a_picture_the_home_screen_would_not_take_is_left_to_the_app(self):
        (self.root / "exefs").mkdir()
        (self.root / "romfs").mkdir()
        (self.root / "icon.jpg").write_bytes(jpeg(512, 512))
        exefs = str(self.root / "exefs")
        self.assertIsNone(self.pg.dump_icon(exefs))
        # The desktop app still offers it: it converts pictures.
        self.assertEqual(eng.dump_icon(exefs), str(self.root / "icon.jpg"))

    def test_not_from_a_shared_folder_or_a_non_picture(self):
        (self.root / "exefs").mkdir()  # exefs in a folder without romfs/: Downloads
        (self.root / "icon.jpg").write_bytes(jpeg())
        self.assertIsNone(self.pg.dump_icon(str(self.root / "exefs")))
        self.assertEqual(eng.dump_icon(str(self.root / "exefs")), "")
        (self.root / "romfs").mkdir()
        (self.root / "icon.jpg").write_bytes(b"not a picture")
        self.assertEqual(eng.dump_icon(str(self.root / "exefs")), "")

    def test_no_icon(self):
        (self.root / "exefs").mkdir()
        self.assertIsNone(self.pg.dump_icon(str(self.root / "exefs")))
        self.assertEqual(eng.dump_icon(str(self.root / "exefs")), "")
        self.assertIsNone(self.pg.dump_icon(""))


if __name__ == "__main__":
    unittest.main()
