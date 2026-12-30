# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The switch in mods.ini that both apps set: hide the Mods, Cheats and Testing tabs."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import sdftp_edit  # noqa: E402


class ModsFileTest(unittest.TestCase):
    def test_settings_app(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe, card = Path(tmp) / "test", Path(tmp) / "card"
            card.mkdir()
            common = []
            for name in ("wholefile", "util"):
                common.append(Path(tmp) / (name + ".o"))
                subprocess.run(["cc", "-std=gnu11", "-D_GNU_SOURCE", "-I", ROOT / "include", "-c",
                                ROOT / "src/common" / (name + ".c"), "-o", common[-1]], check=True)
            subprocess.run(["c++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-fsanitize=address",
                            "-I", ROOT / "include", ROOT / "src/settings/mods_file.cpp",
                            ROOT / "tests/mods_file.cpp", *common, "-o", exe], check=True)
            done = subprocess.run([exe, card], capture_output=True, text=True)
            self.assertIn("MODS_FILE_PASS", done.stdout, done.stderr)

    def test_desktop_app(self):
        def after(data, word):
            return sdftp_edit.edited(data, sdftp_edit.mods_edits(word))
        self.assertEqual(after(None, "hide_mod_tabs=on"), b"hide_mod_tabs = on\n")
        self.assertEqual(after(b"testing = on\nhide_mod_tabs = on\ncheats = off\n", "hide_mod_tabs=off"),
                         b"testing = on\nhide_mod_tabs = off\ncheats = off\n")

    def test_a_new_default_is_for_new_players(self):
        old = b"option = light off Light\noption = same on Same\noption = shown off Shown\n"
        new = b"option = light on Light\noption = same on Same\noption = shown on Shown\noption = more on More\n"
        chosen = b"render = 960x540\noption = shown on\n"
        kept = sdftp_edit.kept_defaults(old, new, chosen)
        self.assertEqual(sdftp_edit.edited(chosen, kept), chosen + b"option = light off\n")
        self.assertEqual(sdftp_edit.edited(None, sdftp_edit.kept_defaults(old, new, None)),
                         b"option = light off\noption = shown off\n")
        self.assertEqual(sdftp_edit.kept_defaults(None, new, None), [])   # a new card
        self.assertEqual(sdftp_edit.kept_defaults(new, new, None), [])    # the next copy

    def test_one_name_everywhere(self):
        """The mods read the line that the apps write."""
        for path in ("mods/pokopia/pkp_settings.cpp", "src/settings/game_tab.cpp", "tools/engine/engine_card.py"):
            for name in ("hide_mod_tabs", "vanilla"):
                self.assertRegex((ROOT / path).read_text(encoding="utf-8"), r'"%s[="]' % name)
        names = {word.partition("=")[0] for word in sdftp_edit.MODS_LINES}
        self.assertEqual(names, {"hide_mod_tabs", "vanilla"})
        self.assertTrue(re.search(r"HideModTabs", (ROOT / "mods/pokopia/ui/pkp_options.cpp").read_text(encoding="utf-8")))


if __name__ == "__main__":
    unittest.main()
