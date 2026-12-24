# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The Activity page of the desktop app does not show the name in the home folder's path."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class HomeNameTest(unittest.TestCase):
    def test_native(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test"
            subprocess.run(["c++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-fsanitize=address",
                            ROOT / "src/gui/paths.cpp", ROOT / "tests/home_name.cpp", "-o", exe], check=True)
            done = subprocess.run([exe], capture_output=True, text=True)
            self.assertIn("HOME_NAME_PASS", done.stdout, done.stderr)

    def test_the_activity_page_uses_it(self):
        source = (ROOT / "src/gui/engine.cpp").read_text(encoding="utf-8")
        self.assertIn("return withoutHome(clean, home);", source)


if __name__ == "__main__":
    unittest.main()
