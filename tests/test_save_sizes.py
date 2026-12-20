"""pack-game.py save sizes: the game's own control data beside the dump
(control.nacp) wins over the profile, the profile is used without it, and
sizes the console would refuse stop the build. Made-up NACP bytes only."""
import importlib.util
import os
import struct
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("pack_game", os.path.join(HERE, "..", "scripts", "pack-game.py"))
pg = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pg)

TID = 0x0100AABBCCDD0000
MIB = 1 << 20


def nacp(sizes=(0, 0, 0, 0)):
    n = bytearray(pg.NACP_SIZE)
    struct.pack_into("<Q", n, pg.NACP_SAVE_OWNER, TID)
    struct.pack_into("<Q", n, pg.NACP_PRESENCE_GROUP, TID)
    for off, v in zip(pg.SAVE_OFFSETS, sizes):
        struct.pack_into("<q", n, off, v)
    return n


class SaveSizes(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        # A dump as o2n_nup.py writes one: <root>/base/exefs.
        self.exefs = os.path.join(self.root, "base", "exefs")
        os.makedirs(self.exefs)

    def tearDown(self):
        self.tmp.cleanup()

    def control(self, sizes, where=None, data=None):
        with open(os.path.join(where or self.root, "control.nacp"), "wb") as f:
            f.write(data if data is not None else nacp(sizes))

    def pack(self, prof):
        """fix_nacp as cmd_pack calls it; the four sizes it wrote."""
        prof = dict(prof)
        prof["game_saves"], _ = pg.dump_saves(self.exefs)
        p = os.path.join(self.root, "out.nacp")
        with open(p, "wb") as f:
            f.write(nacp())
        return pg.fix_nacp(p, TID, prof)

    def test_game_sizes_win(self):
        game = (100 * MIB, 50 * MIB, 1000 * MIB, 500 * MIB)
        self.control(game)
        prof = {"save_size": 64 * MIB, "save_journal_size": 32 * MIB,
                "save_size_max": 4096 * MIB, "save_journal_size_max": 2048 * MIB}
        self.assertEqual(self.pack(prof), game)

    def test_profile_without_control_data(self):
        prof = {"save_size": 64 * MIB, "save_journal_size": 32 * MIB,
                "save_size_max": 4096 * MIB, "save_journal_size_max": 2048 * MIB}
        self.assertEqual(self.pack(prof), (64 * MIB, 32 * MIB, 4096 * MIB, 2048 * MIB))

    def test_game_that_never_grows(self):
        self.control((64 * MIB, 32 * MIB, 0, 0))
        self.assertEqual(self.pack({}), (64 * MIB, 32 * MIB, 0, 0))

    def test_control_beside_plain_dump(self):
        # <dump>/exefs and <dump>/romfs, control.nacp in <dump>.
        dump = os.path.join(self.root, "plain")
        os.makedirs(os.path.join(dump, "romfs"))
        self.exefs = os.path.join(dump, "exefs")
        os.makedirs(self.exefs)
        self.control((16 * MIB, 16 * MIB, 32 * MIB, 32 * MIB), where=dump)
        self.assertEqual(self.pack({}), (16 * MIB, 16 * MIB, 32 * MIB, 32 * MIB))

    def test_not_beside_a_shared_folder(self):
        # An exefs folder alone (no romfs beside it) does not look in its parent.
        alone = os.path.join(self.root, "Downloads")
        self.exefs = os.path.join(alone, "exefs")
        os.makedirs(self.exefs)
        self.control((16 * MIB, 16 * MIB, 0, 0), where=alone)
        self.assertEqual(pg.dump_saves(self.exefs), (None, None))

    def test_refused_sizes(self):
        for bad in ((0, 32 * MIB, 0, 0),                  # no save
                    (64 * MIB, 32 * MIB, 32 * MIB, 0),    # max below the save
                    (64 * MIB + 1, 32 * MIB, 0, 0)):      # not a 16 KiB multiple
            self.control(bad)
            with self.assertRaises(SystemExit, msg=repr(bad)):
                pg.dump_saves(self.exefs)

    def test_wrong_size_file(self):
        self.control(None, data=b"\0" * 100)
        with self.assertRaises(SystemExit):
            pg.dump_saves(self.exefs)


if __name__ == "__main__":
    unittest.main()
