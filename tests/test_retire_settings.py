"""The desktop copy of the settings app retires the old name Ounce2NX.nro:
kept under updates/retired/, never deleted. A folder stands in for the card."""
from pathlib import Path
import shutil
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import o2n_card
import sdftp


class Retire(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        (self.dir / "switch/ounce2nx").mkdir(parents=True)
        self.card = o2n_card.open_card(str(self.dir))  # the old folder's card

    def tearDown(self):
        shutil.rmtree(self.dir)

    def test_kept_not_deleted(self):
        app = self.dir / "switch/ounce2nx"
        (app / "Ounce2NX.nro").write_bytes(b"old one")
        self.assertEqual(sdftp.retire_old_settings(self.card), "/switch/ounce2nx/updates/retired/Ounce2NX.nro")
        self.assertFalse((app / "Ounce2NX.nro").exists())
        self.assertEqual((app / "updates/retired/Ounce2NX.nro").read_bytes(), b"old one")
        # A second old copy never overwrites the first backup.
        (app / "Ounce2NX.nro").write_bytes(b"old two")
        sdftp.retire_old_settings(self.card)
        self.assertEqual((app / "updates/retired/Ounce2NX.nro").read_bytes(), b"old one")
        self.assertEqual((app / "updates/retired/Ounce2NX-1.nro").read_bytes(), b"old two")

    def test_card_that_renames_only_within_a_folder(self):
        # Windows USB (MTP) renames only inside one folder (Reddit report,
        # PKP1.2.1): the old app is copied across, checked, then removed.
        real = self.card.rename

        def rename(src, dst):
            if src.rsplit("/", 1)[0] != dst.rsplit("/", 1)[0]:
                raise o2n_card.CardError("Windows MTP rename requires the source and destination in one folder")
            return real(src, dst)
        self.card.rename = rename
        app = self.dir / "switch/ounce2nx"
        (app / "Ounce2NX.nro").write_bytes(b"old one" * 1000)
        self.assertEqual(sdftp.retire_old_settings(self.card), "/switch/ounce2nx/updates/retired/Ounce2NX.nro")
        self.assertFalse((app / "Ounce2NX.nro").exists())
        self.assertEqual((app / "updates/retired/Ounce2NX.nro").read_bytes(), b"old one" * 1000)

    def test_nothing_to_do(self):
        self.assertIsNone(sdftp.retire_old_settings(self.card))
        self.assertFalse((self.dir / "switch/ounce2nx/updates").exists())


if __name__ == "__main__":
    prog = unittest.main(exit=False, verbosity=1)
    ok = prog.result.wasSuccessful()
    print("RETIRE_SETTINGS_PASS" if ok else "RETIRE_SETTINGS_FAIL")
    sys.exit(0 if ok else 1)
