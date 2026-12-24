# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""A shader pack is translated again when the translator would write other text,
and not because .NET, a self-test or a readme changed. Builds nothing."""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/shaders"))
import o2n_shb_tools  # noqa: E402


class Folder(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.top = Path(folder.name)


class Stamp(Folder):
    """tool_hashes: which files beside the translator count."""

    def setUp(self):
        super().setUp()
        for name in ("uam", "o2n_xlate.dll", "System.Runtime.dll", "host.json"):
            self.write(name, name)
        self.write("o2n_xlate.source", "0123456789abcdef\n")

    def write(self, name, text):
        (self.top / name).write_bytes(text.encode())

    def stamp(self, host=None):
        opts = types.SimpleNamespace(xlate=str(self.top / "o2n_xlate.dll"), uam=str(self.top / "uam"),
                                     host=host and str(self.top / host))
        return o2n_shb_tools.tool_hashes(opts)["xlate"]

    def test_source_counts_and_not_the_dlls(self):
        before = self.stamp()
        self.write("System.Runtime.dll", "a newer .NET")
        self.assertEqual(self.stamp(), before)
        self.write("o2n_xlate.source", "fedcba9876543210\n")
        self.assertNotEqual(self.stamp(), before)

    def test_host_file_counts(self):
        before = self.stamp(host="host.json")
        self.assertNotEqual(before, self.stamp())
        self.write("host.json", "other answers")
        self.assertNotEqual(self.stamp(host="host.json"), before)

    def test_dlls_count_without_a_usable_id(self):
        for text in (None, "", "half an id", "\u00e9"):
            if text is None:
                (self.top / "o2n_xlate.source").unlink()
            else:
                self.write("o2n_xlate.source", text)
            self.write("System.Runtime.dll", "one")
            before = self.stamp()
            self.write("System.Runtime.dll", "two")
            self.assertNotEqual(self.stamp(), before, text)


@unittest.skipIf(os.name == "nt" or not shutil.which("sha256sum"), "runs a part of a bash script")
class SourceId(Folder):
    """source_id of scripts/build-shader-tools.sh: which sources count."""

    XLATE, LIBRARY = "tools/shaders/xlate/", "third_party/ryujinx-shader/"

    def setUp(self):
        super().setUp()
        script = (ROOT / "scripts/build-shader-tools.sh").read_text(encoding="utf-8")
        self.functions = "hash=(sha256sum)\n" + "".join(
            re.search(r"^%s\(\) \{.*?(?:^\}|\}$)\n" % name, script, re.M | re.S).group(0)
            for name in ("hashes_of", "digits", "source_id"))
        for name in (self.XLATE + "Program.cs", self.LIBRARY + "src/Decoder.cs"):
            self.write(name, "code")
        self.before = self.id()

    def write(self, name, text):
        (self.top / name).parent.mkdir(parents=True, exist_ok=True)
        (self.top / name).write_text(text)

    def id(self, *words):
        done = subprocess.run(["bash", "-euo", "pipefail", "-c", self.functions + 'source_id "$@"', "-",
                               *(words or ("10.0.100",))], cwd=self.top, capture_output=True, text=True, check=True)
        self.assertRegex(done.stdout, r"\A[0-9a-f]{16}\n\Z")
        return done.stdout

    def test_source_counts(self):
        self.write(self.LIBRARY + "src/Decoder.cs", "other code")
        changed = self.id()
        self.assertNotEqual(changed, self.before)
        self.write(self.LIBRARY + "src/New.glsl", "")
        self.assertNotEqual(self.id(), changed)

    def test_papers_tests_and_builds_do_not(self):
        for name in ("README.md", "LICENSE.txt", "src/obj/Made.cs", "src/bin/Made.cs"):
            self.write(self.LIBRARY + name, "x")
        self.write(self.XLATE + "HalfLaneTest.cs", "x")
        self.assertEqual(self.id(), self.before)

    def test_dotnet_and_options(self):
        self.assertEqual(self.id("10.0.205"), self.before)
        self.assertNotEqual(self.id("11.0.100"), self.before)
        self.assertNotEqual(self.id("10.0.100", "-p:InvariantGlobalization=true"), self.before)


if __name__ == "__main__":
    unittest.main()
