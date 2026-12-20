#!/usr/bin/env python3
"""Host tests: the engine prefers the ffmpeg the toolkit brings
(external/bin/ffmpeg) over one on the PATH, and the movie tool finds it by
name through the PATH."""
from pathlib import Path
import importlib.util
import os
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("o2n_engine", ROOT / "tools/engine/o2n_engine.py")
eng = importlib.util.module_from_spec(spec)
sys.argv, argv = [str(ROOT / "tools/engine/o2n_engine.py")], sys.argv
spec.loader.exec_module(eng)
sys.argv = argv
EXE = ".exe" if os.name == "nt" else ""


def tool(folder, name):
    p = Path(folder) / (name + EXE)
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text("#!/bin/sh\nexit 0\n")
    p.chmod(0o755)
    return str(p)


class BundledFfmpegTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.repo = self.tmp.name
        self.other = os.path.join(self.repo, "elsewhere")
        tool(self.other, "ffmpeg")
        tool(self.other, "ffprobe")

    def tearDown(self):
        self.tmp.cleanup()

    def test_bundled_ffmpeg_goes_first_on_the_path(self):
        own = os.path.join(self.repo, "external", "bin", "ffmpeg")
        want = tool(own, "ffmpeg")
        tool(own, "ffprobe")
        with mock.patch.object(eng, "REPO", self.repo), \
                mock.patch.dict(os.environ, {"PATH": self.other}):
            self.assertEqual(eng.use_bundled_ffmpeg(), own)
            self.assertEqual(os.environ["PATH"].split(os.pathsep)[0], own)
            self.assertEqual(eng.which_any("ffmpeg"), want)
            eng.use_bundled_ffmpeg()  # a second call adds it once only
            self.assertEqual(os.environ["PATH"].split(os.pathsep).count(own), 1)

    def test_without_a_bundled_ffmpeg_the_path_stays(self):
        with mock.patch.object(eng, "REPO", self.repo), \
                mock.patch.dict(os.environ, {"PATH": self.other}):
            self.assertIsNone(eng.use_bundled_ffmpeg())
            self.assertEqual(os.environ["PATH"], self.other)
            self.assertEqual(eng.which_any("ffmpeg"), os.path.join(self.other, "ffmpeg" + EXE))

    def test_half_a_bundle_is_not_used(self):
        tool(os.path.join(self.repo, "external", "bin", "ffmpeg"), "ffmpeg")
        with mock.patch.object(eng, "REPO", self.repo), \
                mock.patch.dict(os.environ, {"PATH": self.other}):
            self.assertIsNone(eng.use_bundled_ffmpeg())
            self.assertEqual(os.environ["PATH"], self.other)


class MacToolDirTests(unittest.TestCase):
    """Issue #3: on a Mac opened from Finder, Homebrew's ffmpeg is not on the PATH."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.brew = os.path.join(self.tmp.name, "homebrew", "bin")
        self.missing = os.path.join(self.tmp.name, "macports", "bin")
        self.want = tool(self.brew, "ffmpeg")
        tool(self.brew, "ffprobe")

    def tearDown(self):
        self.tmp.cleanup()

    def test_mac_finds_homebrew_ffmpeg_from_a_finder_path(self):
        # Finder's four folders, as empty stand-ins (this test machine may have its own /usr/bin/ffmpeg).
        finder = os.pathsep.join(os.path.join(self.tmp.name, d) for d in ("usr/bin", "bin", "usr/sbin", "sbin"))
        with mock.patch.object(eng.sys, "platform", "darwin"), \
                mock.patch.object(eng, "MAC_TOOL_DIRS", (self.brew, self.missing)), \
                mock.patch.object(eng, "REPO", self.tmp.name), \
                mock.patch.dict(os.environ, {"PATH": finder}):
            eng.use_bundled_ffmpeg()
            parts = os.environ["PATH"].split(os.pathsep)
            self.assertEqual(parts[:4], finder.split(os.pathsep))  # the user's PATH keeps first place
            self.assertEqual(parts[4:], [self.brew])               # only folders that exist are added
            self.assertEqual(eng.which_any("ffmpeg"), self.want)
            eng.use_bundled_ffmpeg()                               # added once only
            self.assertEqual(os.environ["PATH"].split(os.pathsep).count(self.brew), 1)

    def test_other_systems_keep_their_path(self):
        with mock.patch.object(eng.sys, "platform", "linux"), \
                mock.patch.object(eng, "MAC_TOOL_DIRS", (self.brew,)), \
                mock.patch.object(eng, "REPO", self.tmp.name), \
                mock.patch.dict(os.environ, {"PATH": "/usr/bin"}):
            eng.use_bundled_ffmpeg()
            self.assertEqual(os.environ["PATH"], "/usr/bin")


if __name__ == "__main__":
    unittest.main()
