"""Unpacking a NUP keeps the game's own icon next to the dump (icon.jpg or
icon.png), where the desktop app finds it when no icon is chosen. Uses a
stand-in package with made-up bytes: no game data."""
import importlib.util
import os
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("o2n_nup", ROOT / "tools/host/o2n_nup.py")
nup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nup)


class Pkg:
    def __init__(self, kind, icon):
        self.kind, self._icon = kind, icon

    def meta(self):
        return {} if self._icon is None else {nup.T_ICON: self._icon}


JPEG = b"\xff\xd8\xff\xe0" + b"made-up" * 10
PNG = b"\x89PNG\r\n\x1a\n" + b"made-up" * 10


class SaveIcon(unittest.TestCase):
    def test_jpeg_and_png_saved_by_kind(self):
        for data, name in ((JPEG, "icon.jpg"), (PNG, "icon.png")):
            with tempfile.TemporaryDirectory() as td:
                path = nup.save_icon(td, Pkg(nup.BASE, data))
                self.assertEqual(path, os.path.join(td, name))
                self.assertEqual(Path(path).read_bytes(), data)

    def test_existing_icon_stays(self):
        with tempfile.TemporaryDirectory() as td:
            Path(td, "icon.jpg").write_bytes(b"mine")
            path = nup.save_icon(td, Pkg(nup.UPDATE, PNG))
            self.assertEqual(path, os.path.join(td, "icon.jpg"))
            self.assertEqual(Path(path).read_bytes(), b"mine")
            self.assertFalse(Path(td, "icon.png").exists())

    def test_no_icon_or_addon_writes_nothing(self):
        with tempfile.TemporaryDirectory() as td:
            self.assertIsNone(nup.save_icon(td, Pkg(nup.BASE, None)))
            self.assertIsNone(nup.save_icon(td, Pkg(nup.BASE, b"not a picture")))
            self.assertIsNone(nup.save_icon(td, Pkg(nup.ADDON, JPEG)))
            self.assertIsNone(nup.save_icon(td, None))
            self.assertEqual(os.listdir(td), [])


if __name__ == "__main__":
    unittest.main()
