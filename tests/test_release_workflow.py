"""What the release workflow does with a tag: the version check, and the draft it makes."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import textwrap
import unittest

ROOT = Path(__file__).resolve().parents[1]
WORKFLOW = (ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")


class ReleaseWorkflow(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.tree = Path(temp.name)
        (self.tree / "scripts").mkdir()
        (self.tree / "include/o2n").mkdir(parents=True)
        for name in ("release-check.sh", "release-notes.sh"):
            shutil.copy(ROOT / "scripts" / name, self.tree / "scripts" / name)

    def says(self, version, listed):
        header = (ROOT / "include/o2n/version.h").read_text(encoding="utf-8")
        lines = ['#define O2N_VERSION "%s"' % version if line.startswith("#define O2N_VERSION ")
                 else line for line in header.splitlines()]
        (self.tree / "include/o2n/version.h").write_text("\n".join(lines) + "\n")
        (self.tree / "CHANGELOG.md").write_text("# Changes\n\n## %s\n\nA list.\n" % listed)

    def check(self, tag):
        return subprocess.run(["bash", "scripts/release-check.sh", tag], cwd=self.tree,
                              capture_output=True, text=True)

    def test_the_tag_and_the_code_agree(self):
        self.says("PKP9.1", listed="PKP9.1")
        done = self.check("vPKP9.1")
        self.assertEqual(done.returncode, 0, done.stderr)

    def test_a_version_that_was_not_raised_stops_it(self):
        self.says("PKP9.1-pre3", listed="PKP9.1")
        done = self.check("vPKP9.1")
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("PKP9.1-pre3", done.stderr)

    def test_a_missing_list_of_changes_stops_it(self):
        self.says("PKP9.1", listed="PKP9.0")
        done = self.check("vPKP9.1")
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("CHANGELOG.md", done.stderr)

    def test_the_first_job_checks_the_tag(self):
        first = WORKFLOW.split("\n  check:\n", 1)[1].split("\n  switch:\n", 1)[0]
        self.assertIn('./scripts/release-check.sh "$GITHUB_REF_NAME"', first)

    def draft(self, tag):
        """What the last step gives `gh`, with a `gh` that only writes it down."""
        step = WORKFLOW.split("- name: Prepare the release as a draft\n", 1)[1].split("run: |\n", 1)[1]
        self.says(tag[1:], listed=tag[1:])
        for name in ("parts/a.zip", "appimage/a.AppImage", "windows/PKP2NX-windows-x86_64.zip",
                     "macos/PKP2NX-macos-arm64.zip", "bin/gh"):
            (self.tree / name).parent.mkdir(exist_ok=True)
            (self.tree / name).write_text('#!/bin/sh\nprintf "%s\\n" "$@" > given\n')
        (self.tree / "bin/gh").chmod(0o755)
        env = dict(os.environ, GITHUB_REF_NAME=tag, GITHUB_REPOSITORY="a/b",
                   PATH="%s:%s" % (self.tree / "bin", os.environ["PATH"]))
        subprocess.run(["bash", "-e", "-c", textwrap.dedent(step)], cwd=self.tree, env=env, check=True)
        return (self.tree / "given").read_text().splitlines()

    def test_a_test_build_is_marked_as_one(self):
        given = self.draft("vPKP9.1-pre4")
        self.assertIn("--prerelease", given)
        self.assertIn("--draft", given)

    def test_a_release_is_not(self):
        given = self.draft("vPKP9.1")
        self.assertNotIn("--prerelease", given)
        self.assertNotIn("", given)
        self.assertIn("--draft", given)


if __name__ == "__main__":
    unittest.main()
