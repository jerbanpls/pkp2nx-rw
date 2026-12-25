# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The app's title build goes through scripts/pack-game.py, up to the tools that need a keyset."""
import errno
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools", "engine"))
import engine_core as core  # noqa: E402
import engine_doctor  # noqa: E402


class BuildTitle(unittest.TestCase):
    def test_the_packer_gets_the_profile_it_can_read(self):
        packer = core.pack_game()
        asked = []

        def no_tools():
            asked.append("tools")
            raise core.Failure("no_tools", "The profile was read.")

        with tempfile.TemporaryDirectory() as folder, \
                mock.patch.object(core, "pack_game", return_value=packer), \
                mock.patch.object(engine_doctor.work, "check_output"), \
                mock.patch.object(engine_doctor.profiles, "refuse_wrong_dump"), \
                mock.patch.object(packer, "check_runtime"), \
                mock.patch.object(packer, "_find_packer", side_effect=no_tools), \
                mock.patch.dict(os.environ, {"HOME": folder}):
            with self.assertRaises(core.Failure) as stopped:
                engine_doctor.cmd_build_nsp(["pokopia"])
        self.assertEqual((stopped.exception.code, asked), ("no_tools", ["tools"]))

    def test_a_full_drive_leaves_the_title_of_before(self):
        packer = core.pack_game()
        with tempfile.TemporaryDirectory() as folder:
            title = os.path.join(folder, "Demo.nsp")
            runtime, made = os.path.join(folder, "build/pkp2nx-game.nso"), os.path.join(folder, "made.nsp")
            os.mkdir(os.path.dirname(runtime))
            for path, data in (title, b"old"), (runtime, b"runtime"), (made, b"new title"):
                with open(path, "wb") as f:
                    f.write(data)

            def full(_source, target):
                with open(target, "wb") as f:
                    f.write(b"new")
                raise OSError(errno.ENOSPC, os.strerror(errno.ENOSPC))

            def pack():
                packer.cmd_pack("demo")

            with mock.patch.multiple(
                    packer, REPO=folder, check_profile=mock.DEFAULT, check_runtime=mock.DEFAULT,
                    _find_packer=mock.DEFAULT, _find_keys=mock.DEFAULT, _write_npdm=mock.DEFAULT,
                    _write_nacp=mock.DEFAULT, _choose_icon=lambda prof: None,
                    _make_nsp=lambda *_args: made, runtime_version=lambda: "1",
                    read_profile=lambda _p: {"name": "Demo", "folder": "demo", "title_id": 1}), \
                    mock.patch.object(packer.o2n_profile, "nsp_path", return_value=title):
                copy = packer.shutil.copyfile
                with mock.patch.object(packer.shutil, "copyfile",
                                       lambda a, b: (full if a == made else copy)(a, b)), \
                        self.assertRaises(SystemExit):
                    pack()
                self.assertEqual(self.content(title), b"old")
                self.assertEqual([n for n in os.listdir(folder) if n.startswith("Demo")], ["Demo.nsp"])
                pack()
            self.assertEqual(self.content(title), b"new title")
            self.assertEqual(sorted(n for n in os.listdir(folder) if n.startswith("Demo")),
                             ["Demo.nsp", "Demo.nsp.json"])

    @staticmethod
    def content(path):
        with open(path, "rb") as f:
            return f.read()


if __name__ == "__main__":
    unittest.main()
