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

    def pull(self, cuts=(), refuse=(), hang_up=()):
        with FtpCard(self.sd) as server:
            server.cut, server.refuse, server.hang_up = list(cuts), dict(refuse), set(hang_up)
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

    def test_a_refusal_and_a_console_that_is_gone_are_said_in_words(self):
        for how, words in (({"refuse": {"RETR": "550 no"}}, "refused a step (550 no)"),
                           ({"hang_up": {"SIZE"}}, "the connection to the console broke")):
            code, said = self.pull(**how)
            self.assertEqual((code, self.files(self.pc)), (1, {}), said)
            self.assertNotIn("Traceback", said)
            self.assertIn(words, said)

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


class Choosing(Case):
    """What make-zip, extract and to-emulator take for a save."""

    def setUp(self):
        super().setUp()
        self.header = self.tmp / "header.zip"
        backup(self.header, 9)
        self.out = self.tmp / "out.zip"

    def save(self, name, seed, files=GAME_FILES):
        for n in ("G00", "S00"):
            (self.tmp / name / n).mkdir(parents=True)
        for n in files:
            (self.tmp / name / n).write_bytes(random.Random(seed).randbytes(1000))
        return self.tmp / name

    def make(self, source):
        self.out.unlink(missing_ok=True)
        return self.run_tool("make-zip", source, "--header", self.header, "--out", self.out)

    def made(self):
        with zipfile.ZipFile(self.out) as z:
            return z.read(GAME_FILES[0])

    def test_a_save_without_the_games_data_is_refused(self):
        emulator = self.save("emulator", 5)
        before = (emulator / GAME_FILES[0]).read_bytes()
        backup(self.tmp / "half.zip", 1, files=GAME_FILES[1:])
        empty = self.save("empty", 1)
        (empty / GAME_FILES[0]).write_bytes(b"")
        for source in (self.save("half", 1, GAME_FILES[1:]), empty, self.tmp / "half.zip"):
            code, said = self.make(source)
            self.assertEqual((code, self.out.exists()), (1, False), said)
            self.assertIn("no whole Pokopia save", said)
            self.assertEqual(self.run_tool("to-emulator", source, emulator)[0], 1)
        self.assertEqual((emulator / GAME_FILES[0]).read_bytes(), before)
        self.assertEqual([p.name for p in self.tmp.glob("emulator*")], ["emulator"])

    def test_ryujinx_reads_its_save_from_0(self):
        saves = "home/.config/Ryujinx/bis/user/save/"
        for n, name in enumerate(("01/0", "01/1", "02/1")):
            self.save(saves + name, n)
        code, said = self.run_tool("find")
        listed = [line.rsplit("save", 1)[1] for line in said.splitlines()]
        self.assertEqual((code, sorted(listed)), (0, ["/01/0", "/02/1"]), said)
        mine, copy = self.save("mine", 5), self.tmp / saves / "01/1"
        before = (copy / GAME_FILES[0]).read_bytes()
        code, said = self.run_tool("to-emulator", mine, copy)
        self.assertEqual((code, (copy / GAME_FILES[0]).read_bytes()), (1, before), said)
        self.assertIn(str(copy.parent / "0"), said)
        code, said = self.run_tool("to-emulator", mine, copy.parent / "0")
        self.assertEqual((code, (copy.parent / "0" / GAME_FILES[0]).read_bytes()),
                         (0, (mine / GAME_FILES[0]).read_bytes()), said)

    def test_one_of_several_is_never_picked(self):
        one, two = self.save("players/1/save", 1), self.save("players/2/save", 2)
        code, said = self.make(self.tmp / "players")
        self.assertEqual((code, self.out.exists()), (1, False), said)
        self.assertIn(str(one), said)
        self.assertIn(str(two), said)
        code, said = self.make(self.tmp / "players/2")
        self.assertEqual((code, self.made()), (0, (two / GAME_FILES[0]).read_bytes()))
        self.assertIn("Using the save in %s" % two, said)
        both = self.tmp / "both.zip"
        backup(both, 3, tops=("1/", "2/save/"))
        code, said = self.make(both)
        self.assertEqual((code, self.out.exists()), (1, False))
        self.assertIn("2/save", said)

    def test_a_save_beside_an_empty_one_is_taken(self):
        self.save("players/1", 1, ())
        self.save("players/2", 2)
        self.assertEqual(self.make(self.tmp / "players")[0], 0)
        for top in ("", "0/save/"):
            backup(self.tmp / "in.zip", 4, tops=(top,))
            self.assertEqual(self.make(self.tmp / "in.zip")[0], 0)
            self.assertEqual(self.made(), random.Random(4).randbytes(100000))


if __name__ == "__main__":
    unittest.main()
