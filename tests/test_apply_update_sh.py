"""The macOS install script (tools/engine/apply-update.sh), run here with
unzip in place of ditto: the new bundle goes in, the old one stays as
.previous, and a download without PKP2NX.app changes nothing."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "tools/engine/apply-update.sh"


@unittest.skipUnless(shutil.which("unzip"), "needs unzip")
class ApplyUpdateSh(unittest.TestCase):
    def setUp(self):
        self.td = tempfile.TemporaryDirectory()
        self.d = Path(self.td.name)
        self.app = self.d / "Apps" / "PKP2NX.app"
        (self.app / "Contents").mkdir(parents=True)
        (self.app / "Contents" / "version").write_text("old")

    def tearDown(self):
        self.td.cleanup()

    def run_with(self, entries):
        z = self.d / "PKP2NX-macos-arm64.zip"
        with zipfile.ZipFile(z, "w") as f:
            for name, data in entries.items():
                f.writestr(name, data)
        env = dict(os.environ, NO_START="1", TMPDIR=str(self.d))
        return subprocess.run(["sh", str(SCRIPT), "0", str(z), str(self.app)], env=env,
                              capture_output=True, text=True)

    def test_new_bundle_goes_in_and_old_stays(self):
        r = self.run_with({"PKP2NX.app/Contents/version": "new"})
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual((self.app / "Contents" / "version").read_text(), "new")
        self.assertEqual((self.d / "Apps" / "PKP2NX.app.previous" / "Contents" / "version")
                         .read_text(), "old")
        self.assertIn("updated", (self.d / "pkp2nx-update.log").read_text())

    def test_download_without_the_app_changes_nothing(self):
        r = self.run_with({"something/else": "x"})
        self.assertNotEqual(r.returncode, 0)
        self.assertEqual((self.app / "Contents" / "version").read_text(), "old")
        self.assertIn("no PKP2NX.app", (self.d / "pkp2nx-update.log").read_text())

    def test_a_failure_is_shown_and_the_old_app_opens(self):
        """No folder can be made beside the app (macOS runs one from Downloads read-only)."""
        tools = self.d / "bin"
        tools.mkdir()
        for name, text in (("osascript", 'for last; do :; done; echo "$last" > "$SAID"'),
                           ("open", 'echo "$1" >> "$SAID"'), ("mktemp", "exit 1")):
            (tools / name).write_text("#!/bin/sh\n%s\n" % text)
            (tools / name).chmod(0o755)
        env = dict(os.environ, TMPDIR=str(self.d), SAID=str(self.d / "said"),
                   PATH="%s:%s" % (tools, os.environ["PATH"]))
        env.pop("NO_START", None)
        r = subprocess.run(["sh", str(SCRIPT), "0", "none.zip", str(self.app)], env=env)
        self.assertEqual(r.returncode, 1)
        shown, opened = (self.d / "said").read_text().splitlines()
        self.assertIn("The update did not install", shown)
        self.assertEqual(opened, str(self.app))

    def test_the_apps_copy_of_the_download_goes(self):
        script = self.d / "apply-update.sh"
        shutil.copy(SCRIPT, script)
        z = self.d / "PKP2NX-macos-arm64.zip"
        with zipfile.ZipFile(z, "w") as f:
            f.writestr("PKP2NX.app/Contents/version", "new")
        env = dict(os.environ, NO_START="1", TMPDIR=str(self.d))
        subprocess.run(["sh", str(script), "0", str(z), str(self.app)], env=env, check=True)
        self.assertFalse(z.exists())


if __name__ == "__main__":
    unittest.main()
