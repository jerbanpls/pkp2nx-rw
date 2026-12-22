#!/usr/bin/env python3
"""A dump whose RomFS is clearly incomplete is refused before anything is copied (scripts/o2n_profile.py).

Run: python3 -I tests/test_romfs_complete.py
Uses sparse files, so no real game data and no disk space are needed.
"""
import os
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "scripts"))
import o2n_profile  # noqa: E402

PROFILE = os.path.join(HERE, "..", "games", "pokopia")
V300 = 720896
FILES, BYTES = 45, 8209708666


def make_dump(root, files, total):
    """exefs/ and romfs/ beside each other; `files` sparse files that add up to `total` bytes."""
    os.makedirs(os.path.join(root, "exefs"))
    romfs = os.path.join(root, "romfs", "sub")
    os.makedirs(romfs)
    each, rest = divmod(total, max(files, 1))
    for i in range(files):
        with open(os.path.join(romfs, "f%02d.bin" % i), "wb") as f:
            f.truncate(each + (rest if i == 0 else 0))
    return os.path.join(root, "exefs")


class RomfsComplete(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="o2n-romfs-")
        self.addCleanup(shutil.rmtree, self.tmp, True)

    def test_the_profile_lists_what_a_full_dump_holds(self):
        self.assertEqual(o2n_profile.romfs_expected(PROFILE, V300), (FILES, BYTES))

    def test_a_complete_dump_passes(self):
        self.assertIsNone(o2n_profile.romfs_shortfall(PROFILE, make_dump(self.tmp, FILES, BYTES), V300))

    def test_six_files_is_refused(self):  # the black-screen report: 6 files, about 0.9 GB
        msg = o2n_profile.romfs_shortfall(PROFILE, make_dump(self.tmp, 6, 900_000_000), V300)
        self.assertIn("holds 6 files", msg)
        self.assertIn("45 files", msg)
        self.assertIn("incomplete", msg)

    def test_all_files_but_one_big_file_cut_short_is_refused(self):
        self.assertIn("incomplete", o2n_profile.romfs_shortfall(PROFILE, make_dump(self.tmp, FILES, BYTES // 2), V300))

    def test_a_little_under_is_tolerated(self):
        self.assertIsNone(o2n_profile.romfs_shortfall(PROFILE, make_dump(self.tmp, FILES, int(BYTES * 0.995)), V300))

    def test_extra_files_are_fine(self):
        self.assertIsNone(o2n_profile.romfs_shortfall(PROFILE, make_dump(self.tmp, FILES + 3, BYTES + 1000), V300))

    def test_no_romfs_folder_says_nothing_here(self):  # other checks cover a missing folder
        os.makedirs(os.path.join(self.tmp, "exefs"))
        self.assertIsNone(o2n_profile.romfs_shortfall(PROFILE, os.path.join(self.tmp, "exefs"), V300))

    def test_a_version_without_numbers_is_not_checked(self):
        self.assertIsNone(o2n_profile.romfs_expected(PROFILE, 655360))
        self.assertIsNone(o2n_profile.romfs_shortfall(PROFILE, make_dump(self.tmp, 2, 10), 655360))

    def test_the_profile_still_loads(self):  # the new keys are known title keys, not runtime settings
        self.assertIn("romfs_files", o2n_profile.TITLE_KEYS)
        self.assertIn("romfs_files", o2n_profile.VERSION_TITLE_KEYS)
        o2n_profile.lines(PROFILE, V300)


if __name__ == "__main__":
    unittest.main(verbosity=1)
