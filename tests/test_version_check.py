"""The settings app's check that the game part belongs to it (src/settings/version_check.cpp)."""
from pathlib import Path
import re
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

    def test_saves_name_each_game(self):
        """The restore question tells the game versions apart by these build IDs."""
        layouts = (ROOT / "src/save_editor/save_fields.cpp").read_text()
        versions = sorted((ROOT / "games/pokopia/versions").glob("*/version.ini"))
        self.assertTrue(versions)
        for ini in versions:
            text = ini.read_text()
            build = re.search(r"(?m)^module_id = main (\w+)$", text)[1]
            name = re.search(r"(?m)^game_version = ([\d.]+)", text)[1]
            self.assertIn('"%s", "%s"' % (name, build), layouts)


if __name__ == "__main__":
    unittest.main()
