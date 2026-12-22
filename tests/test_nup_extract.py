# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The NUP unpacker (tools/host/o2n_nup.py) on a tiny made-up container: what it
writes, what it keeps on a second run, and damage it refuses."""
import contextlib
import hashlib
import io
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/host"))
import o2n_nup as nup  # noqa: E402
import o2n_nupfile as fmt  # noqa: E402


def container(data=b"program"):
    """One base game whose only file is exefs/main.npdm."""
    pool = b"rootexefsmain.npdm"
    toc_size = fmt.TOC.size + fmt.PKG.size + 2 * fmt.DIR.size + fmt.FILE.size + 2 * 4 + len(pool)
    blob = (fmt.SUPER.size + toc_size + 15) & ~15
    records = fmt.TOC.size + fmt.PKG.size + 2 * fmt.DIR.size + fmt.FILE.size
    toc = b"".join((
        fmt.TOC.pack(b"TOC\x01", 1, 2, 1, records + 8, len(pool), 0),
        fmt.PKG.pack(1, 0, 1, fmt.NO_DIR, 0, fmt.BASE, 0, 0, 0, 0, 0),
        fmt.DIR.pack(0, 4, 0, 1, 0), fmt.DIR.pack(4, 5, 1, 1, 0),
        fmt.FILE.pack(9, 9, len(data), blob, len(data), hashlib.sha256(data).digest(), 0, 0, 0),
        struct.pack("<2I", 1, 2), pool))
    body = toc + bytes(blob - fmt.SUPER.size - len(toc)) + data
    return fmt.SUPER.pack(b"NUP\x01", fmt.SUPER.size, 0, fmt.SUPER.size, len(toc),
                          hashlib.sha256(toc).digest(), blob, fmt.SUPER.size + len(body), 1, 0,
                          bytes(16), bytes(32)) + body


class Extract(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.dir = Path(temp.name)

    def run_extract(self, data):
        (self.dir / "a.nup").write_bytes(data)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = nup.main(["extract", str(self.dir / "a.nup"), str(self.dir / "out"),
                             "--only", "exefs"])
        return code, out.getvalue()

    def test_writes_and_resumes(self):
        self.assertEqual(self.run_extract(container())[0], 0)
        self.assertEqual((self.dir / "out/base/exefs/main.npdm").read_bytes(), b"program")
        code, text = self.run_extract(container())
        self.assertEqual(code, 0)
        self.assertIn("wrote 0 of 1 files", text)

    def test_refused(self):
        good = container()
        for data in (good[:-1], good[:-1] + b"?", good[:200] + b"?" + good[201:]):
            code, text = self.run_extract(data)
            self.assertEqual(code, 1)
            self.assertIn("error: bad_nup:", text)
            self.assertFalse((self.dir / "out/base/exefs/main.npdm").exists())


if __name__ == "__main__":
    unittest.main()
