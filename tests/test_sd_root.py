"""The PC finds the card's PKP2NX folder as the console does
(include/o2n/sdroot.h): /switch/pkp2nx, else the older /switch/ounce2nx,
else /switch/pkp2nx for a new card. The PC never renames it. A folder stands
in for the card."""
from pathlib import Path
import shutil
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import o2n_card
import sdftp


class Root(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        (self.dir / "switch").mkdir()

    def tearDown(self):
        shutil.rmtree(self.dir)

    def opened(self):
        card = o2n_card.open_card(str(self.dir))
        self.assertEqual(sdftp.ROOT, o2n_card.ROOT)
        return card

    def test_new_card(self):
        card = self.opened()
        self.assertEqual(o2n_card.ROOT, "/switch/pkp2nx")
        card.mkdirs("/switch/pkp2nx/games")
        self.assertTrue((self.dir / "switch/pkp2nx/games").is_dir())
        with self.assertRaises(o2n_card.CardError):
            card.mkdirs("/switch/ounce2nx/games")
        self.assertFalse((self.dir / "switch/ounce2nx").exists())

    def test_old_setup_stays_until_the_game_renames_it(self):
        (self.dir / "switch/ounce2nx/games").mkdir(parents=True)
        card = self.opened()
        self.assertEqual(o2n_card.ROOT, "/switch/ounce2nx")
        card.mkdirs("/switch/ounce2nx/games/pokopia")
        with self.assertRaises(o2n_card.CardError):
            card.mkdirs("/switch/pkp2nx/games")
        self.assertFalse((self.dir / "switch/pkp2nx").exists())
        self.assertTrue((self.dir / "switch/ounce2nx/games").is_dir())  # not moved

    def test_renamed(self):
        (self.dir / "switch/ounce2nx").mkdir()
        (self.dir / "switch/pkp2nx/updates").mkdir(parents=True)
        # A file copied by hand into a new, empty folder: the old one stays.
        self.opened()
        self.assertEqual(o2n_card.ROOT, "/switch/ounce2nx")
        (self.dir / "switch/pkp2nx/games").mkdir()
        self.opened()
        self.assertEqual(o2n_card.ROOT, "/switch/pkp2nx")
        # The next card is looked at afresh.
        shutil.rmtree(self.dir / "switch/pkp2nx")
        self.opened()
        self.assertEqual(o2n_card.ROOT, "/switch/ounce2nx")

    def test_rule(self):
        pick = o2n_card.pick_root
        self.assertEqual(pick(lambda p: False), "/switch/pkp2nx")
        self.assertEqual(pick(lambda p: p == "/switch/ounce2nx"), "/switch/ounce2nx")
        self.assertEqual(pick(lambda p: True), "/switch/pkp2nx")
        self.assertEqual(pick(lambda p: p != "/switch/pkp2nx/games"), "/switch/ounce2nx")


if __name__ == "__main__":
    prog = unittest.main(exit=False, verbosity=1)
    ok = prog.result.wasSuccessful()
    print("SD_ROOT_PASS" if ok else "SD_ROOT_FAIL")
    sys.exit(0 if ok else 1)
