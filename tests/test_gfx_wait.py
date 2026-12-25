# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Builds tests/gfx_wait.c for this computer and runs it: src/runtime/gfx.c with the few kernel
calls it makes. libnx's headers are empty here, the test has their names."""
import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
CC = os.environ.get("CC") or shutil.which("cc") or shutil.which("gcc")
LIBNX = ("arm/counter.h", "kernel/svc.h", "result.h", "types.h")


def run(*command):
    return subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)


@unittest.skipIf(CC is None, "no C compiler")
class GfxWaitTest(unittest.TestCase):
    def test_all(self):
        with tempfile.TemporaryDirectory() as out:
            for name in LIBNX:
                path = os.path.join(out, "switch", name)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                open(path, "w").close()
            program = os.path.join(out, "test")
            build = run(CC, "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-I" + out,
                        "-I" + os.path.join(PROJECT, "src", "runtime"),
                        "-I" + os.path.join(PROJECT, "include"),
                        os.path.join(HERE, "gfx_wait.c"), "-o", program)
            self.assertEqual(build.returncode, 0, build.stdout)
            result = run(program)
        self.assertEqual(result.returncode, 0, result.stdout)


if __name__ == "__main__":
    unittest.main()
