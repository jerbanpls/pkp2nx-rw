#!/usr/bin/env python3
"""Host tests for the Windows toolkit's pinned ffmpeg (scripts/o2n_ffmpeg_win.py)."""
from pathlib import Path
import hashlib
import os
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import o2n_ffmpeg_win as ff  # noqa: E402


def fake_zip(path, skip=()):
    with zipfile.ZipFile(path, "w") as z:
        z.writestr(ff.NAME + "/LICENSE.txt", "LGPL")
        z.writestr(ff.NAME + "/bin/ffplay.exe", "not wanted")
        for f in ff.FILES:
            if f not in skip:
                z.writestr(ff.NAME + "/bin/" + f, "data " + f)
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


class FfmpegWinTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def test_download_kept_only_with_the_pinned_hash(self):
        src = self.dir / "src.zip"
        digest = fake_zip(src)
        cache = self.dir / "cache"
        got = ff.fetch(str(cache), src.as_uri(), digest)
        self.assertEqual(Path(got).read_bytes(), src.read_bytes())
        with self.assertRaises(ValueError):
            ff.fetch(str(self.dir / "other"), src.as_uri(), "0" * 64)
        self.assertFalse((self.dir / "other" / ff.FILE).exists())

    def test_extract_puts_the_programs_under_external_bin_ffmpeg(self):
        src = self.dir / "src.zip"
        fake_zip(src)
        files = ff.extract(str(src), str(self.dir / "out"))
        self.assertEqual([rel for rel, _ in files], ["external/bin/ffmpeg/" + f for f in ff.FILES])
        self.assertFalse(any(rel.endswith("ffplay.exe") for rel, _ in files))
        for rel, disk in files:
            self.assertEqual(Path(disk).read_text(), "data " + rel.rsplit("/", 1)[1])

    def test_a_zip_without_ffprobe_is_refused(self):
        src = self.dir / "src.zip"
        fake_zip(src, skip=("ffprobe.exe",))
        with self.assertRaises(ValueError):
            ff.extract(str(src), str(self.dir / "out"))

    def test_the_pin_is_a_full_sha256_and_names_its_sources(self):
        self.assertRegex(ff.SHA256, r"^[0-9a-f]{64}$")
        self.assertIn(ff.SHA256, (ROOT / "third_party/licenses/FFmpeg-Windows-sources.txt").read_text())
        self.assertTrue(ff.URL.endswith("/" + ff.RELEASE + "/" + ff.FILE))


if __name__ == "__main__":
    unittest.main()
