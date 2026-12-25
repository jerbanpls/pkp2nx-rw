# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Save backups between the console's card and this computer (engine_saves.py),
over a test FTP server and with a card folder: whatever happens, no backup that
was there is changed, and nothing half or damaged takes a backup's name.

Run: python3 -I tests/test_saves.py (made-up files, this computer only)
"""
import json
import os
import random
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(REPO / "tests"), str(REPO / "tools/engine"), str(REPO / "scripts")]
import engine_saves  # noqa: E402
from ftp_fixture import FtpCard, NO_PAUSES  # noqa: E402

ENGINE = REPO / "tools/engine/o2n_engine.py"
MORNING, EVENING = "Ann - 2026-12-24_07-05-06.zip", "2026-12-25 20-15-00.zip"


def backup(path, seed, top="", files=("G00/CMNDAT.BIN", "S00/SYDAT.BIN")):
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for name in files:
            z.writestr(top + name, random.Random(seed).randbytes(200000))
    return path.read_bytes()


class Saves(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="o2n-saves-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.sd, self.pc = self.tmp / "card", self.tmp / "pc/save backups"
        (self.sd / "switch/pkp2nx/games").mkdir(parents=True)
        self.app = self.sd / "switch/pkp2nx/saves"
        self.jksv = self.sd / "JKSV/Pokopia"
        self.evening = backup(self.app / EVENING, 1)
        self.morning = backup(self.jksv / MORNING, 2)
        backup(self.sd / "JKSV/Another game/2026-01-01.zip", 3)
        self.server = None

    def run_engine(self, *args, expect=True):
        env = {k: v for k, v in os.environ.items() if not k.startswith("O2N_")}
        env.update(HOME=str(self.tmp))
        via = str(self.sd)
        if self.server:
            env.update(self.server.environment())
            via = "ftp"
        ran = subprocess.run([sys.executable, "-I", "-c", NO_PAUSES, str(ENGINE), "--via", via, *map(str, args)],
                             env=env, capture_output=True, encoding="utf-8", timeout=60)
        lines = [json.loads(line) for line in ran.stdout.splitlines()]
        self.assertEqual(lines[-1]["ok"], expect, ran.stdout)
        return lines[-2]["data"] if expect else lines[-2]

    def on_pc(self):
        return {p.name: p.read_bytes() for p in self.pc.iterdir()} if self.pc.is_dir() else {}

    def test_lists_the_games_backups_newest_first(self):
        data = self.run_engine("saves", self.pc)
        self.assertEqual([(r["name"], r["place"], r["kept"]) for r in data["card"]],
                         [(EVENING, "app", False), (MORNING, "jksv", False)])
        self.assertEqual(data["here"], [])
        self.assertFalse(self.pc.exists())  # reading makes nothing

    def test_copies_what_is_missing_and_only_once(self):
        for server in (False, True):
            with self.subTest(ftp=server):
                shutil.rmtree(self.pc, True)
                if server:
                    self.server = FtpCard(str(self.sd)).__enter__()
                    self.addCleanup(self.server.__exit__, None, None, None)
                data = self.run_engine("save-get", self.pc)
                self.assertEqual(sorted(data["copied"]), sorted([EVENING, MORNING]))
                self.assertEqual(self.on_pc(), {EVENING: self.evening, MORNING: self.morning})
                self.assertTrue(all(r["kept"] for r in data["card"]))
                self.assertEqual(self.run_engine("save-get", self.pc)["copied"], [])

    def test_a_slow_copy_tells_how_far_it_is(self):
        class SlowCard:
            def steady(self, work):
                return work()

            def get(self, _path, local):
                with open(local, "wb") as f:
                    for half in (whole[:200000], whole[200000:]):
                        f.write(half)
                        f.flush()
                        time.sleep(0.8)

        whole, told = self.evening, []
        self.pc.mkdir(parents=True)
        row = {"name": EVENING, "path": "/" + EVENING, "bytes": len(whole)}
        with mock.patch.object(engine_saves.core, "emit", lambda kind, **said: told.append(said["done"])):
            engine_saves._fetch(SlowCard(), row, str(self.pc), 5, 5 + len(whole))
        self.assertEqual((told[0], told[-1]), (5, 5 + len(whole)))
        self.assertIn(5 + 200000, told)
        self.assertEqual(self.on_pc(), {EVENING: whole})

    def test_the_half_file_of_a_stopped_copy_goes(self):
        self.pc.mkdir(parents=True)
        (self.pc / (MORNING + ".part")).write_bytes(b"half")
        (self.pc / "notes.part").write_bytes(b"not ours")
        self.run_engine("save-get", self.pc)
        self.assertEqual(self.on_pc(), {MORNING: self.morning, EVENING: self.evening,
                                        "notes.part": b"not ours"})

    def test_another_backup_of_the_same_name_is_kept_too(self):
        self.pc.mkdir(parents=True)
        (self.pc / EVENING).write_bytes(b"something else")
        data = self.run_engine("save-get", self.pc, "/switch/pkp2nx/saves/" + EVENING)
        numbered = EVENING[:-4] + " (2).zip"
        self.assertEqual(data["copied"], [numbered])
        self.assertEqual(self.on_pc(), {EVENING: b"something else", numbered: self.evening})
        # It is here under that name, and no copy of everything takes it again.
        data = self.run_engine("saves", self.pc)
        self.assertEqual({r["name"]: (r["kept"], r["local"]) for r in data["card"]},
                         {EVENING: (True, numbered), MORNING: (False, "")})
        self.assertEqual({r["name"]: r["on_card"] for r in data["here"]},
                         {EVENING: False, numbered: True})
        self.assertEqual(self.run_engine("save-get", self.pc)["copied"], [MORNING])
        row = next(r for r in self.run_engine("saves", self.pc)["card"] if r["name"] == MORNING)
        self.assertEqual((row["kept"], row["local"]), (True, MORNING))

    def test_a_damaged_backup_does_not_hold_the_others_back(self):
        whole = bytearray(self.evening)
        whole[len(whole) // 3] ^= 255
        (self.app / EVENING).write_bytes(whole)
        data = self.run_engine("save-get", self.pc)
        self.assertEqual((data["copied"], data["damaged"]), ([MORNING], [EVENING]))
        self.assertEqual(self.on_pc(), {MORNING: self.morning})
        # The only one that is not here yet, but nobody named it.
        data = self.run_engine("save-get", self.pc)
        self.assertEqual((data["copied"], data["damaged"]), ([], [EVENING]))
        error = self.run_engine("save-get", self.pc, "/switch/pkp2nx/saves/" + EVENING,
                                expect=False)
        self.assertEqual(error["code"], "bad_backup")

    def test_a_connection_that_breaks_once_is_opened_again(self):
        with FtpCard(str(self.sd)) as self.server:
            self.server.cut = [("RETR", 50000)]
            self.run_engine("save-get", self.pc)
            self.assertEqual(self.server.cut, [])
        self.assertEqual(self.on_pc(), {EVENING: self.evening, MORNING: self.morning})

    def test_a_connection_that_stays_broken_leaves_nothing_half(self):
        with FtpCard(str(self.sd)) as self.server:
            self.server.cut = [("RETR", 50000)] * 9
            error = self.run_engine("save-get", self.pc, expect=False)
        self.assertEqual(error["code"], "lost")
        self.assertEqual(self.on_pc(), {})

    def test_a_connection_that_cannot_be_opened_is_said_in_words(self):
        with FtpCard(str(self.sd)) as self.server:
            for verb in ("PASS", "TYPE"):  # at the login, and at the first look
                self.server.hang_up = {verb}
                error = self.run_engine("card", expect=False)
                self.assertEqual(error["code"], "no_card")
                self.assertIn("stopped answering", error["text"])
            self.server.hang_up, self.server.refuse = set(), {"PASS": "530 no"}
            error = self.run_engine("card", expect=False)
        self.assertEqual(error["code"], "no_card")
        self.assertIn("password", error["text"])

    def test_puts_one_on_the_card_and_never_over_another(self):
        mine = backup(self.tmp / "old" / EVENING, 9, top="save/")
        data = self.run_engine("save-put", self.pc, self.tmp / "old" / EVENING)
        self.assertEqual(data["sent"], EVENING[:-4] + " (2).zip")
        self.assertEqual((self.app / data["sent"]).read_bytes(), mine)
        self.assertEqual((self.app / EVENING).read_bytes(), self.evening)
        # The same once more: it is there already.
        again = self.run_engine("save-put", self.pc, self.tmp / "old" / EVENING)
        self.assertEqual(again["sent"], data["sent"])
        self.assertEqual(len(list(self.app.iterdir())), 2)
        self.assertEqual((self.jksv / MORNING).read_bytes(), self.morning)

    def test_refuses_what_is_no_save(self):
        before = sorted(os.listdir(self.app))
        photo = self.tmp / "photos.zip"
        backup(photo, 4, files=("photo.jpg",))
        (self.tmp / "text.zip").write_text("not a zip")
        for path in (photo, self.tmp / "text.zip", self.tmp / "none.zip"):
            self.assertEqual(self.run_engine("save-put", self.pc, path, expect=False)["code"],
                             "bad_backup")
        self.assertEqual(sorted(os.listdir(self.app)), before)

    def test_deletes_only_the_one_that_is_named(self):
        self.run_engine("save-get", self.pc)
        here = self.run_engine("save-delete-here", self.pc, MORNING)["here"]
        self.assertEqual([r["name"] for r in here], [EVENING])
        self.assertEqual((self.jksv / MORNING).read_bytes(), self.morning)
        data = self.run_engine("save-delete", self.pc, "/JKSV/Pokopia/" + MORNING)
        self.assertEqual([r["name"] for r in data["card"]], [EVENING])
        self.assertFalse((self.jksv / MORNING).exists())
        data = self.run_engine("save-delete", self.pc, "/switch/pkp2nx/saves/" + EVENING, EVENING)
        self.assertEqual((data["card"], data["here"], self.on_pc()), ([], [], {}))
        self.assertTrue((self.sd / "JKSV/Another game/2026-01-01.zip").exists())

    def test_deletes_nothing_that_is_not_in_the_list(self):
        self.run_engine("save-get", self.pc)
        (self.tmp / "pc/other.zip").write_bytes(b"x")
        for path in ("/JKSV/Another game/2026-01-01.zip", "/switch/pkp2nx/saves/none.zip",
                     "/switch/pkp2nx/saves/../games", "/switch/pkp2nx/saves"):
            self.assertEqual(self.run_engine("save-delete", self.pc, path, expect=False)["code"], "gone")
        for name in ("../other.zip", "none.zip", ""):
            self.assertEqual(self.run_engine("save-delete-here", self.pc, name, expect=False)["code"],
                             "gone")
        self.assertTrue((self.tmp / "pc/other.zip").exists())
        self.assertEqual(self.on_pc(), {EVENING: self.evening, MORNING: self.morning})
        self.assertTrue((self.sd / "JKSV/Another game/2026-01-01.zip").exists())

    def test_keeps_the_backup_an_unfinished_restore_needs(self):
        self.run_engine("save-get", self.pc)
        path = "/switch/pkp2nx/saves/" + EVENING
        for note in ("restore-unfinished.txt", "restore-unfinished.txt.new"):
            (self.app / note).write_text("0 0 0\nAnn\nsdmc:%s\nend\n" % path)
            error = self.run_engine("save-delete", self.pc, path, EVENING, expect=False)
            self.assertEqual(error["code"], "in_use")
            (self.app / note).unlink()
        self.assertEqual((self.app / EVENING).read_bytes(), self.evening)
        self.assertIn(EVENING, self.on_pc())

    def test_deletes_and_asks_over_a_broken_connection(self):
        self.run_engine("save-get", self.pc)
        with FtpCard(str(self.sd)) as self.server:
            self.assertTrue(self.run_engine("save-ask", self.pc)["asked"])
            self.server.hang_up = {"DELE"}
            error = self.run_engine("save-delete", self.pc, "/switch/pkp2nx/saves/" + EVENING, EVENING,
                                    expect=False)
            self.assertEqual(error["code"], "lost")
            self.assertIn(EVENING, self.on_pc())  # the copy here goes only after the card's
            self.server.hang_up = set()
            self.run_engine("save-delete", self.pc, "/switch/pkp2nx/saves/" + EVENING, EVENING)
        self.assertEqual(self.on_pc(), {MORNING: self.morning})
        self.assertFalse((self.app / EVENING).exists())

    def test_asks_for_a_backup_and_takes_it_back(self):
        self.assertFalse(self.run_engine("saves", self.pc)["asked"])
        for _ in range(2):
            self.assertTrue(self.run_engine("save-ask", self.pc)["asked"])
        self.assertTrue((self.app / "backup-wanted.txt").exists())
        for _ in range(2):
            self.assertFalse(self.run_engine("save-ask", self.pc, "no")["asked"])
        self.assertEqual([p.name for p in self.app.iterdir()], [EVENING])

    def test_what_is_here_needs_no_card(self):
        shutil.rmtree(self.sd)
        backup(self.pc / MORNING, 2)
        (self.pc / "half.zip.part").write_bytes(b"x")
        data = self.run_engine("saves-here", self.pc)
        self.assertEqual([r["name"] for r in data["here"]], [MORNING])


if __name__ == "__main__":
    unittest.main()
