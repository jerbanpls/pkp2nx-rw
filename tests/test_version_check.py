"""The settings app's check that the game part belongs to it (src/settings/version_check.cpp)."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class VersionCheckTest(unittest.TestCase):
    def test_native(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test"
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address",
                            "-I", ROOT / "include", "-I", ROOT / "src/settings", ROOT / "src/settings/version_check.cpp",
                            ROOT / "tests/version_check.cpp", "-o", exe], check=True)
            card = Path(tmp) / "card"
            card.mkdir()
            self.assertIn("VERSION_CHECK_PASS", subprocess.check_output([exe, card], text=True))

    def test_same_file(self):
        """The runtime writes the file that the app reads, through the one name in version.h."""
        for source in ("src/runtime/logfile.c", "src/settings/version_check.cpp"):
            self.assertIn("O2N_RUNTIME_VERSION_FILE", (ROOT / source).read_text(), source)


if __name__ == "__main__":
    unittest.main()
