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
import o2n_packfile as packfile  # noqa: E402
import o2n_shpack as shpack  # noqa: E402


def module(fill):
    """A DKSH module: header, a program record at 24, code."""
    head = struct.pack("<6I", packfile.DKSH_MAGIC, 24, 64, 64, 24, 1)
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
        self.assertEqual(sorted(packfile.all_shaders(pack)), keys)
        self.assertEqual(Path(pack).read_bytes(), whole)
        fix = packfile.all_shaders(str(self.dir / shpack.FIX_NAME))
        self.assertEqual(list(fix), keys[:1])

    def test_the_files_of_a_pack_change_together(self):
        def shaders(fill):
            return [("%016x" % n, module(fill) * 4) for n in range(1, 21)]

        pack = str(self.dir / "shaders.pack")
        second = self.dir / "shaders.1.pack"
        with contextlib.redirect_stdout(io.StringIO()):
            packfile.write_whole(pack, shaders(1), 7000)
            before = {p.name: p.read_bytes() for p in self.dir.iterdir()}
            self.assertGreater(len(before), 1)
            # Stopped in the second file, cut at another shader, by a full drive.
            second.with_name(second.name + ".tmp").mkdir()
            with self.assertRaises(OSError):
                packfile.write_whole(pack, shaders(2), 5000)
            second.with_name(second.name + ".tmp").rmdir()
            self.assertEqual({p.name: p.read_bytes() for p in self.dir.iterdir()}, before)
            packfile.write_whole(pack, shaders(2), 1 << 20)
        self.assertEqual([p.name for p in self.dir.iterdir()], ["shaders.pack"])
        self.assertEqual(len(packfile.all_shaders(pack)), 20)

    def test_romfs_pack(self):
        src, out = self.dir / "romfs", self.dir / "pack"
        (src / "empty").mkdir(parents=True)
        (src / "a").write_bytes(b"abc")
        (src / "b").write_bytes(b"d" * 20)
        pack, index = romfs.Pack(str(out), log=lambda line: None), out / "index"
        self.assertTrue(pack.update(str(src))[1])
        self.assertFalse(pack.update(str(src))[1])
        self.assertEqual((out / "0").read_bytes(), b"abc" + bytes(13) + b"d" * 20)
        _, entries = romfs.check_index(index.read_bytes(), index)
        self.assertEqual(entries, [("a", 0, 3, False), ("b", 16, 20, False),
                                   ("empty", 0, 0, True)])
        with self.assertRaises(romfs.Error):
            romfs.check_index(index.read_bytes()[:-1], index)


if __name__ == "__main__":
    unittest.main()
