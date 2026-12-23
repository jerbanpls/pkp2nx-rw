# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The shader pack writer and the RomFS packer (tools/host) on made-up files:
round trips, the fix pack, a second run, and a damaged index."""
import contextlib
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/host"))
import o2n_romfs_pack as romfs  # noqa: E402
import o2n_shpack as shpack  # noqa: E402


def module(fill):
    """A DKSH module: header, a program record at 24, code."""
    head = struct.pack("<6I", shpack.DKSH_MAGIC, 24, 64, 64, 24, 1)
    return head + bytes(24) + bytes([fill]) * (64 + 64 - 48)


class Packers(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.dir = Path(temp.name)

    def test_shader_pack_and_fix(self):
        keys = ["%016x" % n for n in range(1, 21)]
        note = json.dumps({"stage": "vs"}).encode()

        def keep(some, fill):
            with shpack.Store(str(self.dir)) as store:
                for key in some:
                    store.put(key, {shpack.MODULE: module(fill), shpack.NOTE: note})

        keep(keys, 1)
        pack = str(self.dir / "shaders.pack")
        with contextlib.redirect_stdout(io.StringIO()):
            shpack.make_pack(pack, [str(self.dir)], 1 << 20, None, False)
            whole = Path(pack).read_bytes()
            keep(keys[:1], 2)
            shpack.make_pack(pack, [str(self.dir)], 1 << 20, None, True)
        self.assertEqual(sorted(shpack.all_shaders(pack)), keys)
        self.assertEqual(Path(pack).read_bytes(), whole)
        fix = shpack.all_shaders(str(self.dir / shpack.FIX_NAME))
        self.assertEqual(list(fix), keys[:1])

    def test_romfs_pack(self):
        src, out = self.dir / "romfs", self.dir / "pack"
        (src / "empty").mkdir(parents=True)
        (src / "a").write_bytes(b"abc")
        (src / "b").write_bytes(b"d" * 20)
        self.assertTrue(romfs.build(str(src), str(out), lambda line: None)[1])
        self.assertFalse(romfs.build(str(src), str(out), lambda line: None)[1])
        self.assertEqual((out / "0").read_bytes(), b"abc" + bytes(13) + b"d" * 20)
        _, entries = romfs.read_index(str(out / "index"))
        self.assertEqual(entries, [("a", 0, 3, False), ("b", 16, 20, False),
                                   ("empty", 0, 0, True)])
        (out / "index").write_bytes((out / "index").read_bytes()[:-1])
        with self.assertRaises(romfs.Error):
            romfs.read_index(str(out / "index"))


if __name__ == "__main__":
    unittest.main()
