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
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "engine"))
import engine_remove as remove  # noqa: E402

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

    def test_a_file_that_is_no_pack_is_not_chosen(self):
        other = os.path.join(self.tmp, "notes.pack")
        with open(other, "w") as f:
            f.write("no")
        for key in ("shader_pack", "movie_pack"):
            self.assertEqual(self.run_engine("set-local", "made-up", key + "=" + other)["code"], "bad_pack")
        self.assertFalse(os.path.exists(os.path.join(self.repo, "games", "made-up", "local.ini")))

    def test_the_tabs_of_the_mods_on_a_card(self):
        self.repo = ROOT
        card = os.path.join(self.tmp, "card")
        os.makedirs(os.path.join(card, "switch", "pkp2nx", "games", "pokopia"))
        for tabs, wanted in (("hidden", "on"), ("shown", "off")):
            data = self.run_engine("--via", card, "mod-tabs", "pokopia", tabs)
            self.assertEqual(data.get("data", data).get("mod_tabs"), tabs, data)
            with open(os.path.join(card, "switch", "pkp2nx", "games", "pokopia", "mods.ini")) as f:
                self.assertIn("hide_mod_tabs = " + wanted, f.read())

    def test_vanilla_mode_on_a_card(self):
        self.repo = ROOT
        card = os.path.join(self.tmp, "card")
        game = os.path.join(card, "switch", "pkp2nx", "games", "pokopia")
        os.makedirs(game)
        with open(os.path.join(game, "mods.ini"), "w") as f:
            f.write("camera_aim = on\n")
        for word in ("on", "off"):
            data = self.run_engine("--via", card, "vanilla", "pokopia", word)
            self.assertEqual(data.get("data", data).get("vanilla"), word, data)
            with open(os.path.join(game, "mods.ini")) as f:
                self.assertEqual(f.read(), "camera_aim = on\nvanilla = %s\n" % word)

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
            with open(path, "wb") as f:
                f.write(b"O2NSHPK1")
        self.run_engine("set-local", "made-up", "shader_pack=" + chosen)
        data = self.run_engine("remove-local", "made-up", "pack")["data"]
        self.assertEqual(data["removed"], [{"part": "pack", "path": own}])
        self.assertTrue(os.path.isfile(chosen))


class RemoveLocal(unittest.TestCase):
    """What a removal here does to the packs that are chosen."""

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.homes = {version: os.path.join(temp.name, str(version)) for version in (1, 2)}
        self.packs = {}
        for version, home in self.homes.items():
            os.makedirs(home)
            self.packs[version] = os.path.join(home, "shaders.pack")
            open(self.packs[version], "wb").close()
        self.chosen = {"shader_pack": self.packs[1], "movie_pack": ""}
        self.dropped = []
        targets = [("pack", self.packs[1]), ("pack", self.packs[2])]
        for part, name, value in (
                (remove.profiles, "profile_dir", lambda folder: temp.name),
                (remove.profiles, "game_info", lambda folder: {}),
                (remove.work, "game_versions", lambda folder: [1, 2]),
                (remove.work, "job_dir", lambda folder, version=None: self.homes[version or 1]),
                (remove, "local_targets", lambda *args: targets),
                (remove.dumps, "version_local", lambda folder: self.chosen),
                (remove.dumps, "choose_pack",
                 lambda folder, key, value: self.chosen.update({key: value})),
                (remove.record, "read_copied", lambda folder: {}),
                (remove.record, "drop_copied", lambda folder, parts: self.dropped.extend(parts))):
            patch = mock.patch.object(part, name, value)
            patch.start()
            self.addCleanup(patch.stop)
        remove.work.write_kept("g", 2, {"shader_pack": self.packs[2], "movie_pack": "/m"})

    def test_no_version_keeps_a_pack_that_went(self):
        remove.cmd_remove_local(["g", "pack"])
        self.assertEqual((self.chosen["shader_pack"], self.dropped), ("", ["pack"]))
        self.assertEqual(remove.work.read_kept("g", 2), {"shader_pack": "", "movie_pack": "/m"})

    def test_a_file_in_use_keeps_only_its_own_choice(self):
        delete = os.remove

        def in_use(path):
            if path == self.packs[2]:
                raise PermissionError(13, "in use", path)
            delete(path)

        with mock.patch.object(remove.os, "remove", in_use), \
                self.assertRaises(remove.core.Failure) as caught:
            remove.cmd_remove_local(["g", "pack"])
        self.assertEqual(caught.exception.code, "not_deleted")
        self.assertEqual(self.chosen["shader_pack"], "")
        self.assertEqual(remove.work.read_kept("g", 2)["shader_pack"], self.packs[2])


if __name__ == "__main__":
    unittest.main()
