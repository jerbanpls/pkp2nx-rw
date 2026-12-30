# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The NUP unpacker (tools/host/o2n_nup.py) on a tiny made-up container: what it
writes, what it keeps on a second run, and damage it refuses."""
import contextlib
import hashlib
import io
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/host"))
import o2n_nup as nup  # noqa: E402
import o2n_nupfile as fmt  # noqa: E402
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/engine"))
import engine_core  # noqa: E402
import engine_nup  # noqa: E402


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

    def test_a_path_too_long_for_windows_is_named(self):
        long = "/" + "a" * 250 + "/game.nup"
        for system, path, words in (("nt", long, "260"), ("nt", "/gone.nup", "is not there"),
                                    ("posix", long, "is not there")):
            with self.subTest(system=system, path=path[-20:]), \
                    mock.patch.object(engine_nup.core, "full", lambda p: p), \
                    mock.patch.object(engine_nup.os, "name", system), \
                    mock.patch.object(engine_nup.os.path, "isfile", lambda p: False), \
                    self.assertRaises(engine_core.Failure) as raised:
                engine_nup._paths(["folder", path])
            self.assertIn(words, str(raised.exception))

    def test_refused(self):
        good = container()
        for data in (good[:-1], good[:-1] + b"?", good[:200] + b"?" + good[201:]):
            code, text = self.run_extract(data)
            self.assertEqual(code, 1)
            self.assertIn("error: bad_nup:", text)
            self.assertFalse((self.dir / "out/base/exefs/main.npdm").exists())

    def test_a_virus_scanner_is_waited_for(self):
        """As Windows does it: a file that is open cannot get its name."""
        move = nup.os.replace
        for refusals, wanted in ((3, 0), (100000, 1)):
            left = [None] * refusals

            def busy(part, path, left=left):
                if left and path.endswith("main.npdm"):
                    left.pop()
                    raise PermissionError(13, "in use", part)
                move(part, path)

            with self.subTest(refusals=refusals), \
                    mock.patch.object(nup.os, "replace", busy), \
                    mock.patch.object(nup, "SCANNER_DONE_IN", 0.3), \
                    mock.patch.object(nup, "WINDOWS", True):
                code, text = self.run_extract(container())
                self.assertEqual(code, wanted, text)
                self.assertEqual("error: in_use:" in text, bool(wanted))
            shutil.rmtree(self.dir / "out")


if __name__ == "__main__":
    unittest.main()
