"""pack-game.py fix_nacp: every console language listed (all_languages, on by
default), every title slot named, and off leaves nacptool's list. Made-up
NACP bytes only."""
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


def nacptool_like():
    n = bytearray(0x4000)
    n[0:4] = b"Game"
    n[0x200:0x206] = b"Author"
    for i in range(1, 12):  # nacptool fills the first 12 slots
        n[i * 0x300:(i + 1) * 0x300] = n[0:0x300]
    struct.pack_into("<I", n, pg.NACP_SUPPORTED_LANGUAGES, 0x0BFF)
    struct.pack_into("<Q", n, pg.NACP_SAVE_OWNER, TID)
    struct.pack_into("<Q", n, pg.NACP_PRESENCE_GROUP, TID)
    return n


class NacpLanguages(unittest.TestCase):
    def run_fix(self, prof):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "control.nacp")
            with open(p, "wb") as f:
                f.write(nacptool_like())
            pg.fix_nacp(p, TID, prof)
            with open(p, "rb") as f:
                return f.read()

    def test_default_lists_all(self):
        n = self.run_fix({})
        self.assertEqual(struct.unpack_from("<I", n, pg.NACP_SUPPORTED_LANGUAGES)[0], 0xFFFF)
        for i in range(16):
            self.assertEqual(n[i * 0x300:i * 0x300 + 4], b"Game", "slot %d" % i)
            self.assertEqual(n[i * 0x300 + 0x200:i * 0x300 + 0x206], b"Author")

    def test_off_keeps_nacptool(self):
        n = self.run_fix({"all_languages": "off"})
        self.assertEqual(struct.unpack_from("<I", n, pg.NACP_SUPPORTED_LANGUAGES)[0], 0x0BFF)
        self.assertEqual(n[12 * 0x300:12 * 0x300 + 4], b"\0\0\0\0")

    def test_bad_value_refused(self):
        with self.assertRaises(SystemExit):
            self.run_fix({"all_languages": "maybe"})


if __name__ == "__main__":
    unittest.main()
