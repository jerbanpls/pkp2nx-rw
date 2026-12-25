# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The settings app says of a language pack what the runtime does with it, however the game's
data lies on the card: as a folder, with files in parts, or packed."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/host"))
import o2n_romfs_pack  # noqa: E402

FLAGS = ["-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined", "-D_GNU_SOURCE",
         "-I", ROOT / "include", "-I", ROOT / "src/runtime"]


class LangpackLine(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.top = Path(tmp.name)
        objects = []
        for name in ("runtime/romfs_list", "common/romfs", "common/util", "common/log"):
            objects.append(cls.top / (Path(name).name + ".o"))
            subprocess.run(["cc", "-std=gnu11", *FLAGS, "-c", ROOT / "src" / (name + ".c"),
                            "-o", objects[-1]], check=True)
        cls.exe = cls.top / "line"
        subprocess.run(["c++", "-std=c++17", *FLAGS, "-I", ROOT / "src/settings",
                        ROOT / "tests/langpack_line.cpp", ROOT / "src/settings/langpack.cpp",
                        *objects, "-o", cls.exe], check=True)

    def setUp(self):
        self.game, self.pack = self.top / "romfs", self.top / "langpack"
        for folder in (self.game, self.pack, self.top / "romfs.o2n-pack"):
            shutil.rmtree(folder, ignore_errors=True)
        self.put(self.game / "font/a.bin", 100)
        self.put(self.game / "font/b.bin", 50)

    def put(self, path, size):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"x" * size)

    def line(self, *more):
        return subprocess.run([self.exe, self.pack, self.game, *more], check=True,
                              capture_output=True, text=True).stdout.strip()

    def test_folder(self):
        self.assertEqual(self.line(), "Language pack: none")
        self.put(self.pack / "other.bin", 5)
        self.assertIn("not used. ", self.line())
        self.assertIn("has no file the game has", self.line())
        self.put(self.pack / "font/a.bin", 120)
        self.assertIn("Language pack: 1 file replaces the game's", self.line())
        self.put(self.pack / "font/b.bin", 0)
        self.assertRegex(self.line(), "not used. .*b.bin is empty")

    def test_pack_with_its_romfs_folder(self):
        self.put(self.pack / "romfs/font/a.bin", 120)
        self.assertIn("1 file replaces", self.line())

    def test_file_in_parts(self):
        (self.game / "font/a.bin").unlink()
        self.put(self.game / "font/a.bin.o2n-parts/0", 60)
        self.put(self.game / "font/a.bin.o2n-parts/1", 40)
        self.put(self.pack / "font/a.bin", 120)
        self.assertIn("1 file replaces", self.line())

    def test_packed(self):
        o2n_romfs_pack.Pack(str(self.top / "romfs.o2n-pack"), log=lambda *_: None).update(str(self.game))
        shutil.rmtree(self.game)
        self.put(self.pack / "font/a.bin", 120)
        self.put(self.pack / "font/b.bin", 9)
        self.assertIn("2 files replace the game's", self.line())

    def test_hidden_file(self):
        self.put(self.pack / "font/a.bin", 120)
        self.assertIn("has no file the game has", self.line("font/a.bin"))

    def test_no_data(self):
        self.put(self.pack / "font/a.bin", 120)
        shutil.rmtree(self.game)
        self.assertIn("not used. cannot list", self.line())


if __name__ == "__main__":
    unittest.main()
