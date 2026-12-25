# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The app's title build goes through scripts/pack-game.py, up to the tools that need a keyset."""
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


if __name__ == "__main__":
    unittest.main()
