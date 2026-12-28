# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The player's own copy of ldn_mitm on its way to the card (engine_link_play.py):
the author's zip or the program alone, never over another file, and nothing that
is no program.

Run: python3 -I tests/test_engine_link_play.py (made-up files, this computer only)
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
ENGINE = REPO / "tools/engine/o2n_engine.py"
PLACE = "atmosphere/contents/4200000000000010/exefs.nsp"
ONE, TWO = b"PFS0" + b"1" * 5000, b"PFS0" + b"2" * 5000


class LinkPlay(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="o2n-link-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.home = self.tmp / "card/switch/pkp2nx"
        (self.home / "games").mkdir(parents=True)
        self.there = self.home / "ldn_mitm"
        self.repo = self.tmp / "repo"  # no settings app built in it
        self.repo.mkdir()

    def zip(self, name, files):
        with zipfile.ZipFile(self.tmp / name, "w", zipfile.ZIP_DEFLATED) as z:
            for path, data in files.items():
                z.writestr(path, data)
        return self.tmp / name

    def send(self, path, expect=True):
        env = {k: v for k, v in os.environ.items() if not k.startswith("O2N_")}
        env.update(HOME=str(self.tmp))
        ran = subprocess.run([sys.executable, "-I", str(ENGINE), "--repo", str(self.repo), "--via",
                              str(self.tmp / "card"), "link-play", str(path)],
                             env=env, capture_output=True, encoding="utf-8", timeout=60)
        lines = [json.loads(line) for line in ran.stdout.splitlines()]
        self.assertEqual(lines[-1]["ok"], expect, ran.stdout)
        return lines[-2]["data"]["sent"] if expect else lines[-2]["code"]

    def test_takes_the_authors_zip_and_the_program_alone(self):
        author = self.zip("nightly.zip", {PLACE: ONE, "switch/ldnmitm_config/ldnmitm_config.nro": b"x"})
        self.assertEqual(self.send(author), "nightly.nsp")
        (self.tmp / "exefs.nsp").write_bytes(TWO)
        self.assertEqual(self.send(self.tmp / "exefs.nsp"), "exefs.nsp")
        self.assertEqual({p.name: p.read_bytes() for p in self.there.iterdir()},
                         {"nightly.nsp": ONE, "exefs.nsp": TWO})

    def test_never_over_another_version(self):
        self.send(self.zip("ldn.zip", {PLACE: ONE}))
        self.assertEqual(self.send(self.zip("ldn.zip", {PLACE: ONE})), "ldn.nsp")
        self.assertEqual(self.send(self.zip("ldn.zip", {PLACE: TWO})), "ldn (2).nsp")
        self.assertEqual((self.there / "ldn.nsp").read_bytes(), ONE)

    def test_refuses_what_is_no_program(self):
        (self.tmp / "text.nsp").write_text("no program " * 500)
        (self.tmp / "cut.zip").write_bytes(self.zip("whole.zip", {PLACE: ONE}).read_bytes()[:60])
        (self.tmp / "huge.nsp").write_bytes(b"PFS0" + bytes(5 << 20))
        for path in ("text.nsp", "cut.zip", "huge.nsp", "none.zip"):
            self.assertEqual(self.send(self.tmp / path, expect=False), "bad_link_play")
        for files in ({"exefs.nsp": ONE}, {PLACE: b"short"}, {PLACE: bytes(5 << 20)},
                      {"a/" + PLACE: ONE, "b/" + PLACE: TWO}):
            self.assertEqual(self.send(self.zip("bad.zip", files), expect=False), "bad_link_play")
        self.assertFalse(self.there.exists())


if __name__ == "__main__":
    unittest.main()
