# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Builds tests/dxbc_container.cpp for this computer and runs it."""
import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
LIBRARY = os.path.join(os.path.dirname(HERE), "third_party", "lsfg-deko3d")
CXX = os.environ.get("CXX") or shutil.which("c++") or shutil.which("g++")


@unittest.skipIf(CXX is None, "no C++ compiler")
class DxbcContainerTest(unittest.TestCase):
    def test_all(self):
        with tempfile.TemporaryDirectory() as out:
            program = os.path.join(out, "test")
            for command in ([CXX, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                             "-I" + os.path.join(LIBRARY, "include"),
                             os.path.join(HERE, "dxbc_container.cpp"),
                             os.path.join(LIBRARY, "src", "dxbc_container.cpp"), "-o", program],
                            [program]):
                ran = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                     text=True)
                self.assertEqual(ran.returncode, 0, ran.stdout)


if __name__ == "__main__":
    unittest.main()
