#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The shader pack's build job (engine_shaders.py) with stand-ins for the
extractor and the builder: what counts as built, and what is done again."""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "engine"))
import engine_core as core  # noqa: E402
import engine_shaders as shaders  # noqa: E402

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
# Writes a pack whose index has shader 1111..., or what replaces it if keys are named.
PACKING_BUILDER = """import json, os, struct, sys
def value(name):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else None
keys = open(value("--keys")).read().split() if value("--keys") else []
with open(value("--pack"), "wb") as f:
    f.write(struct.pack("<8sIIQQ", b"O2NSHPK1", 1, 0, int(("2" if keys else "1") * 16, 16), 0))
with open(os.path.join(os.path.dirname(sys.argv[0]), "runs"), "a") as f:
    f.write(json.dumps([value("--pack"), value("--base"), *keys]) + "\\n")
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
        for part in ("tools", "scripts"):
            os.symlink(os.path.join(ROOT, part), os.path.join(self.tmp, "repo", part))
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

    def test_watching_a_build_that_ends_without_a_record(self):
        with mock.patch.object(shaders, "_job_of", return_value="made-up"), \
                mock.patch.object(shaders, "_follow"), \
                mock.patch.object(shaders.work, "read_job", side_effect=[{"state": "running"}, None]), \
                self.assertRaises(core.Failure) as stopped:
            shaders.cmd_job_watch([])
        self.assertEqual(stopped.exception.code, "job_stopped")

    def test_a_better_finder_of_shaders_extracts_again(self):
        self.build()
        self.build()
        self.assertEqual(self.extractions(), 1)
        self.write("tools/shaderfind/files.py", "# finds more")
        self.build()
        self.build()
        self.assertEqual(self.extractions(), 2)

    def test_a_good_pack_gets_only_what_it_lacks(self):
        old, new, kept = "1" * 16, "2" * 16, "3" * 16
        self.builder = self.write("tools/o2n_shbuild.py", PACKING_BUILDER)
        _said, job = self.build()
        pack, fix = job["pack"], os.path.join(os.path.dirname(job["pack"]), "shaders.fix.pack")
        self.assertEqual(self.runs()[-1][:2], [pack, None])
        profile = os.path.join(self.tmp, "repo/games/made-up")
        with open(os.path.join(profile, "profile.ini"), "a") as f:
            f.write("option = light off Light\nshader_swap = @light %s %s\n"
                    "shader_swap = @light %s %s\n" % (old, new, "4" * 16, "5" * 16))
        # The fix pack there has a shader of its own, which stays.
        with open(fix, "wb") as f:
            f.write(struct.pack("<8sIIQQ", b"O2NSHPK1", 1, 0, int(kept, 16), 0))
        said, job = self.build()
        self.assertEqual((job["state"], job["pack"], job["built"]["pack"]), ("done", pack, pack), said)
        self.assertEqual(self.runs()[-1], [fix, fix, old])
        # Nothing is left to add (4444... is no shader of this game): all of it again.
        self.build()
        self.assertEqual(self.runs()[-1][:2], [pack, None])

    def runs(self):
        """[pack, base, *keys] of each run of the builder."""
        with open(os.path.join(self.tmp, "tools/runs")) as f:
            return [json.loads(line) for line in f]


class ReplaceText(unittest.TestCase):
    """As Windows does it: no move over a file that a reader has open."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder, self.path = folder.name, os.path.join(folder.name, "job.json")
        core.replace_text(self.path, "old")

    def write(self, refusals):
        """What the file holds after a write that is refused so many times."""
        move, left = os.replace, [None] * refusals

        def busy(part, path):
            if left:
                left.pop()
                raise PermissionError(13, "in use")
            move(part, path)

        with mock.patch.object(core.os, "replace", busy), mock.patch.object(core.os, "name", "nt"), \
                mock.patch.object(core, "READER_DONE_IN", 0.2):
            core.replace_text(self.path, "new")

    def test_a_reader_is_waited_for(self):
        self.write(3)
        with open(self.path) as f:
            self.assertEqual(f.read(), "new")

    def test_one_that_stays_is_an_error_and_leaves_no_file(self):
        with self.assertRaises(PermissionError):
            self.write(1000)
        self.assertEqual(os.listdir(self.folder), ["job.json"])


if __name__ == "__main__":
    unittest.main()
