"""The missing game files check end to end: scripts/sdftp.py copies a small dump's
romfs folder to a card folder (big files in parts), and the launcher's check
(src/common/romfs_expect.c, built here with $CC or cc) reads what it wrote.

Run: python3 -I tests/test_romfs_expect_push.py
"""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "scripts"))

import o2n_card  # noqa: E402
import sdftp  # noqa: E402

SOURCES = ("tests/test_romfs_expect.c", "src/common/romfs_expect.c", "src/common/romfs.c", "src/common/util.c")
BIN = None  # of setUpModule


def setUpModule():
    global BIN
    folder = tempfile.TemporaryDirectory()
    unittest.addModuleCleanup(folder.cleanup)
    BIN = os.path.join(folder.name, "romfs_expect")
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Iinclude", *SOURCES, "-o", BIN],
                   cwd=REPO, check=True)


def check(folder):
    r = subprocess.run([BIN, "--check", str(folder)], capture_output=True, text=True)
    return r.returncode, r.stdout.strip()


class RomfsExpectPush(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        t = Path(self.tmp.name)
        self.dump = t / "dump"
        (self.dump / "exefs").mkdir(parents=True)
        src = self.dump / "romfs"
        (src / "sub").mkdir(parents=True)
        (src / "a.bin").write_bytes(b"a" * 100)
        (src / "sub" / "c.bin").write_bytes(b"c" * 50)
        (src / "sub" / "big.bin").write_bytes(b"b" * 2500)
        (t / "card").mkdir()
        self.card = o2n_card.LocalCard(str(t / "card"))
        self.prof = {"exefs": str(self.dump / "exefs"), "version": 0, "folder": "pokopia"}
        # Small split sizes so big.bin goes to the card in parts, as a 4 GiB file would.
        self.saved = (sdftp.ROMFS_SPLIT, sdftp.ROMFS_PART)
        sdftp.ROMFS_SPLIT, sdftp.ROMFS_PART = 2048, 1024
        self.on_card = Path(self.card.root) / sdftp.ROOT.lstrip("/") / "games/pokopia/base/romfs"

    def tearDown(self):
        sdftp.ROMFS_SPLIT, sdftp.ROMFS_PART = self.saved
        self.tmp.cleanup()

    def test_whole_copy_passes_and_a_missing_file_stops(self):
        sdftp.push_base_romfs(self.card, self.prof, False)
        expect = Path(str(self.on_card) + ".o2n-expect").read_text()
        self.assertIn("files 3\n", expect)
        self.assertIn("bytes 2650\n", expect)
        self.assertTrue((self.on_card / "sub/big.bin.o2n-parts/2").is_file())
        rc, out = check(self.on_card)
        self.assertEqual((rc, out), (0, "OK"))
        # A copy that stopped before its biggest file (smallest go first).
        for part in sorted((self.on_card / "sub/big.bin.o2n-parts").iterdir()):
            part.unlink()
        (self.on_card / "sub/big.bin.o2n-parts").rmdir()
        rc, out = check(self.on_card)
        self.assertEqual(rc, 1, out)
        self.assertIn("2 of 3 files", out)
        # Copying again finishes it.
        sdftp.push_base_romfs(self.card, self.prof, False)
        self.assertEqual(check(self.on_card), (0, "OK"))

    def test_list_is_written_before_the_files(self):
        order = []
        real_put = self.card.put

        def put(local, path, *a, **k):
            order.append(path)
            return real_put(local, path, *a, **k)
        self.card.put = put
        sdftp.push_base_romfs(self.card, self.prof, False)
        self.assertTrue(order[0].endswith("/base/romfs.o2n-expect"), order[:2])

    def test_packed_copy_removes_the_folder_list(self):
        sdftp.push_base_romfs(self.card, self.prof, False)
        self.assertTrue(Path(str(self.on_card) + ".o2n-expect").is_file())
        sdftp.push_base_romfs(self.card, self.prof, False, pack=True)
        self.assertFalse(Path(str(self.on_card) + ".o2n-expect").exists())
        self.assertEqual(check(self.on_card), (0, "OK"))


if __name__ == "__main__":
    unittest.main()
