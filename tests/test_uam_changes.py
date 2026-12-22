# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Compiled shaders of players survive a new uam only if tools/shaders/uam/changes.json
knows its id. Checks that the list ends with the patch as it is, and that no version that
players may have got lost. Builds nothing."""
import hashlib
import json
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PATCH = "tools/shaders/uam/o2n-uam.patch"
sys.path.insert(0, str(ROOT / "tools/shaders"))
import o2n_shbuild  # noqa: E402

# Every id a release or a build since then has printed.
SEEN = ("fb141eb4223094fb", "e015ad728c5b1a80", "6f5c8745a605bd60", "c58abcd065ab8d34",
        "2bf21eb582484388", "6ce34ac323909363", "5b915a8c7a831351")


def patch_id():
    """UAM_STAMP of scripts/build-shader-tools.sh: the commit's line and sha256sum's."""
    script = (ROOT / "scripts/build-shader-tools.sh").read_text(encoding="utf-8")
    commit = re.search(r"^UAM_COMMIT=([0-9a-f]{40})$", script, re.M).group(1)
    patch = hashlib.sha256((ROOT / PATCH).read_bytes()).hexdigest()
    return hashlib.sha256(("%s\n%s  %s\n" % (commit, patch, PATCH)).encode()).hexdigest()[:16]


class Changes(unittest.TestCase):
    def setUp(self):
        text = (ROOT / "tools/shaders/uam/changes.json").read_text(encoding="utf-8")
        self.ids = [c["id"] for c in json.loads(text)["changes"]]
        self.now = o2n_shbuild.UamChanges("no-such-uam", patch_id())

    def keeps(self, old, glsl, module=b"\0" * 4096):
        with tempfile.NamedTemporaryFile() as f:
            f.write(module)
            f.flush()
            return self.now.keeps({"rc": 0, "uam": "0" * 16, "uam_id": old}, glsl, f.name)

    def test_ends_with_this_patch(self):
        self.assertEqual(self.ids[-1], patch_id(), "the patch changed: it needs an entry in changes.json")

    def test_no_version_lost(self):
        self.assertEqual(tuple(self.ids[:len(SEEN)]), SEEN)
        for old in SEEN:
            self.assertIsNotNone(self.now.steps(old), old)

    def test_own_implementation_changes_no_module(self):
        self.assertEqual(self.now.steps(SEEN[-1]), [[]])
        for text in (b"void main() {}", b"#pragma o2n_omap f\ndFdy(x)", b"#pragma o2n_gs_passthrough\n"):
            self.assertTrue(self.keeps(SEEN[-1], text))

    def test_older_rules_still_reach(self):
        self.assertFalse(self.keeps(SEEN[-2], b"#pragma o2n_omap f\n"))
        self.assertTrue(self.keeps(SEEN[-2], b"void main() {}"))
        self.assertFalse(self.keeps(SEEN[4], b"#pragma o2n_gs_passthrough\n"))
        self.assertFalse(self.keeps("0123456789abcdef", b"void main() {}"))

    def test_patch_is_whole_and_names_its_licence(self):
        patch = (ROOT / PATCH).read_text(encoding="utf-8")
        for new in re.findall(r"^\+\+\+ b/(\S+)$", patch, re.M):
            if "--- /dev/null\n+++ b/%s\n" % new in patch:
                head = patch.split("+++ b/%s\n" % new, 1)[1][:400]
                self.assertIn("SPDX-License-Identifier: GPL-3.0-or-later", head, new)
        check = subprocess.run(["git", "apply", "--numstat", str(ROOT / PATCH)], capture_output=True, text=True)
        self.assertEqual(check.returncode, 0, check.stderr)


if __name__ == "__main__":
    unittest.main()
