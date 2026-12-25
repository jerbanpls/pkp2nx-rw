# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""scripts/pkp-save.py: a copied backup is whole or not there, and only a save
with the game's data in it is made into a zip.

Run: python3 -I tests/test_pkp_save.py (made-up files, this computer only)
"""
import os
import random
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(REPO / "tests")]
from ftp_fixture import FtpCard, NO_PAUSES  # noqa: E402

TOOL = REPO / "scripts/pkp-save.py"
GAME_FILES = ("G00/CMNDAT.BIN", "S00/SYDAT.BIN")


def backup(path, seed, tops=("",), files=GAME_FILES):
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(".nx_save_meta.bin", b"header")
        for top in tops:
            for name in files:
                z.writestr(top + name, random.Random(seed).randbytes(100000))
    return path.read_bytes()


class Case(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="o2n-pkp-save-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)

    def run_tool(self, *args, **env):
        """(exit code, what was printed) of one run."""
        clean = {k: v for k, v in os.environ.items() if not k.startswith(("O2N_", "XDG_"))}
        ran = subprocess.run([sys.executable, "-c", NO_PAUSES, str(TOOL), *map(str, args)],
                             env={**clean, "HOME": str(self.tmp / "home"),
                                  "PYTHONPATH": str(TOOL.parent), **env},
                             capture_output=True, encoding="utf-8", timeout=60)
        return ran.returncode, ran.stdout + ran.stderr

    def files(self, folder):
        return {p.name: p.read_bytes() for p in folder.iterdir()} if folder.is_dir() else {}


class Pull(Case):
    def setUp(self):
        super().setUp()
        self.sd = self.tmp / "card"
        self.there = self.sd / "JKSV/Pokopia"
        self.one = backup(self.there / "a.zip", 1)
        self.two = backup(self.there / "b.zip", 2)
        self.pc = self.tmp / "pc/Pokopia"

    def pull(self, cuts=()):
        with FtpCard(self.sd) as server:
            server.cut = list(cuts)
            return self.run_tool("pull", "--out", self.pc.parent, **server.environment())

    def test_a_connection_that_breaks_once(self):
        code, said = self.pull([("RETR", 50000)])
        self.assertEqual((code, self.files(self.pc)), (0, {"a.zip": self.one, "b.zip": self.two}), said)

    def test_a_connection_that_stays_broken_leaves_no_half_backup(self):
        code, said = self.pull([("RETR", 50000)] * 5)
        self.assertEqual((code, self.files(self.pc)), (1, {}), said)
        self.assertNotIn("Traceback", said)
        self.assertEqual(self.pull()[0], 0)
        self.assertEqual(self.files(self.pc), {"a.zip": self.one, "b.zip": self.two})

    def test_half_a_backup_from_before_is_copied_again_and_a_whole_one_stays(self):
        self.pc.mkdir(parents=True)
        (self.pc / "a.zip").write_bytes(self.one[:50000])
        mine = backup(self.pc / "b.zip", 3)
        code, said = self.pull()
        self.assertEqual((code, self.files(self.pc)), (0, {"a.zip": self.one, "b.zip": mine}), said)

    def test_a_backup_that_is_damaged_on_the_card(self):
        broken = bytearray(self.one)
        broken[len(broken) // 3] ^= 255
        (self.there / "a.zip").write_bytes(broken)
        code, said = self.pull()
        self.assertEqual((code, self.files(self.pc)), (1, {"b.zip": self.two}), said)
        self.assertIn("damaged on the card: a.zip", said)


if __name__ == "__main__":
    unittest.main()
