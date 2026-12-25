# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The settings app installs the copied title (src/settings/install.cpp), on a made-up console that
fails at every step. Made-up files only."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PLAIN = ["-Wall", "-Wextra", "-Werror", "-I", ROOT / "include", "-I", ROOT / "src/settings"]
CHECKED = [*PLAIN, "-g", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]
COMMON = ("codec", "config", "util", "bisect", "peek", "upscale", "patch", "log", "wholefile")


class InstallTitleTest(unittest.TestCase):
    def test_native(self):
        with tempfile.TemporaryDirectory() as tmp:
            objects = []
            for source in (*("src/common/%s.c" % name for name in COMMON),
                           "src/settings/platform_desktop.c", "src/settings/titles_desktop.c"):
                objects.append(Path(tmp) / (Path(source).stem + ".o"))
                # The hash is most of the time, and test_codec.c is what tests it.
                how = [*PLAIN, "-O2"] if source.endswith("codec.c") else CHECKED
                subprocess.run(["cc", "-std=gnu11", *how, "-Wno-unused-parameter", "-c",
                                ROOT / source, "-o", objects[-1]], check=True)
            exe = Path(tmp) / "test"
            subprocess.run(["c++", "-std=c++17", *CHECKED, ROOT / "src/settings/install.cpp",
                            ROOT / "tests/install_title.cpp", *objects, "-lm", "-pthread", "-o",
                            exe], check=True)
            ran = subprocess.run([exe, tmp], capture_output=True, text=True, timeout=90)
            self.assertIn("INSTALL_TITLE_PASS", ran.stdout, ran.stdout + ran.stderr)


if __name__ == "__main__":
    unittest.main()
