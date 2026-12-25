#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The shader pack's build job (engine_shaders.py) with stand-ins for the
extractor and the builder: what counts as built, and what is done again."""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = os.path.join(ROOT, "tools", "engine", "o2n_engine.py")

EXTRACTOR = """import os, sys
out = sys.argv[3]
os.makedirs(out, exist_ok=True)
open(os.path.join(out, "shaders.tsv"), "w").write("key\\none\\ntwo\\n")
open(os.path.join(out, "summary.txt"), "w").write("2 shaders\\n")
open(os.path.join(os.path.dirname(sys.argv[0]), "ran"), "a").write("x")
"""
BUILDER = """import os, sys
status = int(os.environ["TEST_STATUS"])
if status in (0, 3):
    open(sys.argv[sys.argv.index("--pack") + 1], "wb").write(b"pack")
os.makedirs(sys.argv[-1], exist_ok=True)
open(os.path.join(sys.argv[-1], "failed.txt"), "w").write("two\\n" if status else "")
sys.exit(status)
"""


class Job(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="o2n-shader-job-")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.write("dump/exefs/main", "code")
        self.write("dump/exefs/main.npdm", "npdm")
        os.makedirs(os.path.join(self.tmp, "dump/romfs"))
        self.write("repo/games/made-up/profile.ini", "name = Made Up\nfolder = made-up\nversion = 0\n")
        self.write("repo/games/made-up/local.ini", "exefs = %s\n" % os.path.join(self.tmp, "dump/exefs"))
        self.extractor = self.write("tools/o2n_shextract.py", EXTRACTOR)
        self.reader = self.write("tools/shaderfind/files.py", "")
        self.builder = self.write("tools/o2n_shbuild.py", BUILDER)

    def write(self, name, text):
        path = os.path.join(self.tmp, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)
        return path

    def build(self, status=0):
        """The job's last answer, and job.json after it."""
        env = {k: v for k, v in os.environ.items() if not k.startswith("O2N_")}
        env.update(HOME=self.tmp, O2N_WORK=os.path.join(self.tmp, "work"), TEST_STATUS=str(status),
                   O2N_SHEXTRACT=self.extractor, O2N_SHBUILD=self.builder)
        ran = subprocess.run([sys.executable, "-I", ENGINE, "--repo", os.path.join(self.tmp, "repo"),
                              "job-run", "shaders", "made-up", "1"],
                             env=env, capture_output=True, encoding="utf-8", timeout=60)
        with open(os.path.join(self.tmp, "work/made-up/job.json")) as f:
            return json.loads(ran.stdout.splitlines()[-2]), json.load(f)

    def extractions(self):
        with open(os.path.join(self.tmp, "tools/ran")) as f:
            return len(f.read())

    def test_a_pack_without_some_shaders_is_built_and_chosen(self):
        said, job = self.build(3)
        self.assertEqual((job["state"], job["failed"]), ("done", 1), said)
        with open(os.path.join(self.tmp, "repo/games/made-up/local.ini")) as f:
            self.assertIn("shader_pack = " + job["pack"], f.read())

    def test_a_builder_that_stops_is_a_failure(self):
        for status in (1, 2):
            said, job = self.build(status)
            self.assertEqual((said["code"], job["state"]), ("tool_failed", "failed"))

    def test_a_better_finder_of_shaders_extracts_again(self):
        self.build()
        self.build()
        self.assertEqual(self.extractions(), 1)
        self.write("tools/shaderfind/files.py", "# finds more")
        self.build()
        self.build()
        self.assertEqual(self.extractions(), 2)


if __name__ == "__main__":
    unittest.main()
