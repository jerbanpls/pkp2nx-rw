# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Builds tests/share_core3.c for this computer and runs it. Undefined behaviour traps in any
case; wrong memory accesses are looked for where the compiler has its library for that."""
import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
CC = os.environ.get("CC") or shutil.which("cc") or shutil.which("gcc")
STRICT = ["-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
          "-Wno-unused-function",  # gate_threads.h has more than this test needs
          "-fsanitize=undefined", "-fsanitize-undefined-trap-on-error"]


def run(*command):
    return subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)


@unittest.skipIf(CC is None, "no C compiler")
class ShareCore3Test(unittest.TestCase):
    def test_all(self):
        source = os.path.join(HERE, "share_core3.c")
        folders = ["-I" + os.path.join(PROJECT, *f) for f in (("src", "runtime"), ("include",))]
        with tempfile.TemporaryDirectory() as out:
            program = os.path.join(out, "test")
            for memory in (["-fsanitize=address"], []):
                build = run(CC, *STRICT, *memory, *folders, source, "-o", program)
                if build.returncode == 0:
                    break
            self.assertEqual(build.returncode, 0, build.stdout)
            result = run(program)
        self.assertEqual(result.returncode, 0, result.stdout)


if __name__ == "__main__":
    unittest.main()
