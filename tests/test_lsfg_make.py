# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The settings app makes the frame generation files (src/settings/lsfg_make.cpp): the files that were
there stay until new ones are complete. Made-up files, and no shader compiler."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
CHECKED = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-I", ROOT / "include", "-I",
           ROOT / "src/settings", "-g", "-O1", "-fsanitize=address,undefined",
           "-fno-sanitize-recover=undefined"]


class LsfgMakeTest(unittest.TestCase):
    @unittest.skipIf(hasattr(os, "geteuid") and os.geteuid() == 0, "root may write everywhere")
    def test_native(self):
        with tempfile.TemporaryDirectory() as tmp:
            objects = []
            for source in ("src/settings/platform_desktop.c", "src/settings/platform_desktop_saves.c"):
                objects.append(Path(tmp) / (Path(source).stem + ".o"))
                subprocess.run(["cc", "-std=gnu11", *CHECKED, "-c", ROOT / source, "-o", objects[-1]],
                               check=True)
            exe = Path(tmp) / "test"
            subprocess.run(["c++", "-std=c++17", *CHECKED, ROOT / "src/settings/lsfg_make.cpp",
                            ROOT / "tests/lsfg_make.cpp", *objects, "-o", exe], check=True)
            ran = subprocess.run([exe, Path(tmp) / "card"], capture_output=True, text=True, timeout=60)
            self.assertIn("LSFG_MAKE_PASS", ran.stdout, ran.stdout + ran.stderr)


if __name__ == "__main__":
    unittest.main()
