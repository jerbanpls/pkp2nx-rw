# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The receipt that the engine puts beside a copied title, install/<Name>.install.ini,
over a test FTP server and with a card folder: it only ever vouches for a whole title,
and it goes again when it is missing.

Run: python3 -I tests/test_title_receipt.py (made-up files, this computer only)
"""
import hashlib
import json
import os
import random
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(REPO / "tests")]
from ftp_fixture import FtpCard, NO_PAUSES  # noqa: E402

ENGINE = REPO / "tools/engine/o2n_engine.py"
INSTALL = "switch/pkp2nx/install/"
RECEIPT = "/" + INSTALL + "Demo.install.ini"


class Case(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="o2n-receipt-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.sd = self.tmp / "card"
        (self.sd / "switch/pkp2nx/games").mkdir(parents=True)
        self.repo = self.tmp / "repo"
        self.write("games/demo/profile.ini",
                   "name = Demo\nfolder = demo\ntitle_id = 0x0100000000abc000\n")
        self.title = self.build(1, "PKP9.1")
        self.server = None

    def write(self, name, data):
        path = self.repo / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data if isinstance(data, bytes) else data.encode())

    def build(self, seed, version):
        title = random.Random(seed).randbytes(300000 + seed)
        self.write("build/games/Demo.nsp", title)
        self.write("build/games/Demo.nsp.json", json.dumps({"icon": None, "version": version}))
        return title

    def serve(self):
        self.server = FtpCard(self.sd)
        self.server.__enter__()
        self.addCleanup(self.server.__exit__)
        return self.server

    def run_engine(self, *args, expect=True):
        env = {k: v for k, v in os.environ.items() if not k.startswith("O2N_")}
        env.update(HOME=str(self.tmp))
        via = str(self.sd)
        if self.server:
            env.update(self.server.environment())
            via = "ftp"
        ran = subprocess.run([sys.executable, "-I", "-c", NO_PAUSES, str(ENGINE), "--repo",
                              str(self.repo), "--via", via, *args], env=env, capture_output=True, encoding="utf-8",
                             timeout=60)
        lines = [json.loads(line) for line in ran.stdout.splitlines()]
        self.assertEqual(lines[-1]["ok"], expect, ran.stdout)
        return lines[-2]["data"] if expect else lines[-2]

    def on_card(self, name):
        place = self.sd / INSTALL / name
        return place.read_bytes() if place.is_file() else None

    def receipt(self):
        text = (self.on_card("Demo.install.ini") or b"").decode()
        return dict(line.split(" = ") for line in text.splitlines() if not line.startswith("#"))

    def assert_vouched(self, title, version):
        self.assertEqual(self.on_card("Demo.nsp"), title)
        self.assertEqual(self.receipt(), {
            "file": "Demo.nsp", "size": str(len(title)), "title_id": "0100000000abc000",
            "sha256": hashlib.sha256(title).hexdigest(), "version": version})


class Receipt(Case):
    def check_a_new_title(self):
        data = self.run_engine("push", "demo", "nsp")
        self.assertEqual((data["reinstall"], data["installable"]), (True, True))
        self.assert_vouched(self.title, "PKP9.1")
        self.assert_vouched_again()

    def assert_vouched_again(self):
        newer = self.build(2, "PKP9.2")
        self.run_engine("push", "demo", "nsp")
        self.assert_vouched(newer, "PKP9.2")

    def test_ftp(self):
        self.serve()
        self.check_a_new_title()

    def test_folder(self):
        self.check_a_new_title()

    def test_a_cut_between_title_and_receipt(self):
        self.run_engine("push", "demo", "nsp")
        newer = self.build(2, "PKP9.2")
        server = self.serve()
        # The title goes in one piece; the connection ends in the receipt.
        server.refuse = {"STOR %s.part" % RECEIPT: "426 gone"}
        self.run_engine("push", "demo", "nsp", expect=False)
        self.assertEqual(self.on_card("Demo.nsp"), newer)
        self.assertEqual(self.receipt()["version"], "PKP9.1")  # fits nothing: the console refuses
        server.refuse = {}
        data = self.run_engine("push", "demo", "nsp")
        self.assertTrue(data["installable"])
        self.assert_vouched(newer, "PKP9.2")

    def test_a_cut_in_the_receipt_leaves_none(self):
        self.run_engine("push", "demo", "nsp")
        (self.sd / INSTALL / "Demo.install.ini").unlink()
        self.serve().cut = [("STOR", 10), *[("APPE", 10)] * 4]  # the title is the same and does not go
        self.run_engine("push", "demo", "nsp", expect=False)
        self.assertIsNone(self.on_card("Demo.install.ini"))

    def test_remove_takes_both(self):
        self.run_engine("push", "demo", "nsp")
        gone = self.run_engine("remove", "demo", "title")["removed"]
        self.assertEqual(sorted(os.path.basename(g["path"]) for g in gone),
                         ["Demo.install.ini", "Demo.nsp"])
        self.assertEqual(list((self.sd / INSTALL).iterdir()), [])


class Changed(Case):
    """push changed, with everything but the title and game.ini missing here."""

    def setUp(self):
        super().setUp()
        self.first = self.run_engine("push", "demo", "changed")

    def test_only_when_missing_or_stale(self):
        self.assertEqual(self.run_engine("push", "demo", "changed")["pushed"], [])
        self.assert_vouched(self.title, "PKP9.1")

        (self.sd / INSTALL / "Demo.install.ini").unlink()
        data = self.run_engine("push", "demo", "changed")
        self.assertEqual((data["pushed"], data["reinstall"]), (["nsp"], False))
        self.assert_vouched(self.title, "PKP9.1")

        (self.sd / INSTALL / "Demo.install.ini").write_text("file = Demo.nsp\nsize = 5\n")
        self.run_engine("push", "demo", "changed")
        self.assert_vouched(self.title, "PKP9.1")

    def test_a_copy_of_an_older_app(self):
        path = self.repo / "games/demo/copied.json"
        copied = json.loads(path.read_text())
        self.assertTrue(copied["parts"]["title"].pop("receipt"))
        path.write_text(json.dumps(copied))
        (self.sd / INSTALL / "Demo.install.ini").unlink()
        data = self.run_engine("push", "demo", "changed")
        self.assertEqual((data["pushed"], data["installable"]), (["nsp"], True))
        self.assert_vouched(self.title, "PKP9.1")

    def test_a_pack_that_waits_is_asked_for_again(self):
        def pack():
            data = self.run_engine("push", "demo", "changed")
            kept = json.loads((self.repo / "games/demo/copied.json").read_text())["parts"]["pack"]
            return data["pushed"], bool(data["pack_waits"]), "waits" in kept

        self.write("games/demo/local.ini", "shader_pack = %s\n" % (self.repo / "work/shaders.pack"))
        self.write("work/shaders.pack", b"O2NSHPK1" + b"plain" * 9)
        self.assertEqual(pack(), (["pack"], False, False))
        self.write("work/shaders.pack", b"PKPSHPK2" + b"small" * 9)  # the game has not run since
        for _again in range(2):
            self.assertEqual(pack(), (["pack"], True, True))
        self.write("work/shaders.pack", b"PKPSHPK2" + b"other" * 10)
        self.assertEqual(pack(), (["pack"], True, True))
        self.write("work/shaders.pack", b"O2NSHPK1" + b"plain" * 10)
        self.assertEqual(pack(), (["pack"], False, False))

    def test_a_pack_of_another_dump_does_not_wait_for_rescue(self):
        def other_dump():
            path = self.repo / "games/demo/copied.json"
            record = json.loads(path.read_text())
            self.assertIn("dump", record["parts"]["pack"])
            record["parts"]["pack"]["dump"] = {"main": "of another version of the game"}
            path.write_text(json.dumps(record))

        def pack():
            data = self.run_engine("push", "demo", "changed")
            kept = json.loads((self.repo / "games/demo/copied.json").read_text())["parts"]["pack"]
            return (self.sd / "switch/pkp2nx/games/demo/shaders.pack").read_bytes()[:8], bool(data["pack_waits"]), "waits" in kept

        self.write("dump/exefs/main", b"\0" * 0x40 + b"new".ljust(32, b"\0"))
        self.write("dump/exefs/main.npdm", b"META")
        self.write("dump/romfs/data.bin", b"data")
        self.write("games/demo/local.ini", "shader_pack = %s\nexefs = %s\n" % (self.repo / "work/shaders.pack", self.repo / "dump/exefs"))
        self.write("work/shaders.pack", b"O2NSHPK1" + b"plain" * 9)
        self.assertEqual(pack(), (b"O2NSHPK1", False, False))
        self.write("work/shaders.pack", b"PKPSHPK2" + b"small" * 9)
        other_dump()
        self.assertEqual(pack(), (b"O2NSHPK1", True, False))  # not started yet: asked for again, never "done"
        build = b"new".ljust(8, b"\0").hex()
        for name, data in (("../PKP2NX-Rescue/inventory", "rescue-v1 t g m - 21 %s %s\n0 9 - -\n" % ("0" * 16, build)),
                           ("../PKP2NX-Rescue/original-1.bin", "NRO0\0PKP2NX PKP1.4.4\0"),
                           ("games/demo/logs/runtime-version.txt", "PKP1.5 %s\n" % build)):
            path = self.sd / "switch/pkp2nx" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(data)
        self.assertEqual(pack(), (b"PKPSHPK2", False, False))

    def test_another_card_is_told_of(self):
        self.assertEqual(self.run_engine("card")["other_card"], [])
        shutil.rmtree(self.sd / "switch")
        self.assertEqual(self.run_engine("card")["other_card"], ["demo"])

    def test_another_card_without_a_built_title(self):
        (self.repo / "build/games/Demo.nsp").unlink()
        self.assertEqual(self.run_engine("push", "demo", "changed", expect=False)["code"], "no_nsp")
        shutil.rmtree(self.sd / "switch")
        self.assertNotIn("nsp", self.run_engine("push", "demo", "changed")["pushed"])
        self.assertEqual(self.run_engine("card")["other_card"], [])
        copied = json.loads((self.repo / "games/demo/copied.json").read_text())
        self.assertNotIn("title", copied["parts"])  # that one is on the card before

    def test_a_receipt_alone_is_no_title(self):
        (self.sd / INSTALL / "Demo.nsp").unlink()
        self.assertEqual(self.run_engine("card")["dropped"], {"demo": ["title"]})


if __name__ == "__main__":
    unittest.main()
