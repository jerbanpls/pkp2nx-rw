#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Host tests for the engine's entry point: the lines it answers in, local.ini,
and what it refuses to remove. Made-up files only."""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = os.path.join(ROOT, "tools", "engine", "o2n_engine.py")


class EngineProtocol(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="o2n-engine-")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.repo = os.path.join(self.tmp, "repo")
        game = os.path.join(self.repo, "games", "made-up")
        os.makedirs(game)
        with open(os.path.join(game, "profile.ini"), "w") as f:
            f.write("name = Made Up\nfolder = made-up\nversion = 0\n")

    def run_engine(self, *args):
        env = {k: v for k, v in os.environ.items() if not k.startswith("O2N_")}
        env.update(HOME=self.tmp, O2N_WORK=os.path.join(self.tmp, "work"))
        ran = subprocess.run([sys.executable, "-I", ENGINE, "--repo", self.repo, *args], env=env,
                             capture_output=True, encoding="utf-8", timeout=60)
        lines = [json.loads(line) for line in ran.stdout.splitlines()]
        self.assertEqual((lines[0]["t"], lines[-1]["t"]), ("hello", "end"))
        self.assertEqual(lines[-1]["ok"], ran.returncode == 0)
        return lines[-2]

    def test_an_unknown_command_lists_the_commands(self):
        error = self.run_engine("nothing")
        self.assertEqual(error["code"], "usage")
        for name in ("hello", "job-run", "lsfg-status"):
            self.assertIn(name, error["text"])

    def test_set_local_writes_and_removes_a_key(self):
        local = os.path.join(self.repo, "games", "made-up", "local.ini")
        with open(local, "w") as f:
            f.write("# movie_pack = /example\nshader_pack = /a\nshader_pack = /b\n")
        data = self.run_engine("set-local", "made-up", "movie_pack=/m", "shader_pack=/c")["data"]
        self.assertEqual(data["local"]["movie_pack"], os.path.abspath("/m"))
        with open(local) as f:
            self.assertEqual(f.read().count("shader_pack"), 1)
        self.run_engine("set-local", "made-up", "shader_pack=")
        with open(local) as f:
            self.assertIn("# shader_pack = \n", f.read())

    def test_state_names_the_work_folder_of_all_games(self):
        """The app offers it as the folder to change; "work" is this game's own, deeper in it."""
        self.repo = ROOT  # needs the shader tools; it only reads
        data = self.run_engine("state", "pokopia")["data"]
        self.assertEqual(data["work_root"], os.path.join(self.tmp, "work"))
        self.assertTrue(data["work"].startswith(data["work_root"] + os.sep))

    def test_remove_local_takes_only_the_apps_own_pack(self):
        own = os.path.join(self.tmp, "work", "made-up", "shaders.pack")
        chosen = os.path.join(self.tmp, "mine", "shaders.pack")
        for path in (own, chosen):
            os.makedirs(os.path.dirname(path))
            open(path, "wb").close()
        self.run_engine("set-local", "made-up", "shader_pack=" + chosen)
        data = self.run_engine("remove-local", "made-up", "pack")["data"]
        self.assertEqual(data["removed"], [{"part": "pack", "path": own}])
        self.assertTrue(os.path.isfile(chosen))


if __name__ == "__main__":
    unittest.main()
