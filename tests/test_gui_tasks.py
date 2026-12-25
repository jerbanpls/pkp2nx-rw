# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The desktop app's tasks and its list of save backups, with a stand-in engine."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class GuiTasksTest(unittest.TestCase):
    def test_native(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test"
            sources = [ROOT / "src/gui" / name for name in ("tasks.cpp", "saves.cpp", "json.cpp")]
            subprocess.run(["c++", "-std=c++17", "-Wall", "-fsanitize=address",
                            *sources, ROOT / "tests/gui_tasks.cpp", "-o", exe], check=True)
            done = subprocess.run([exe], capture_output=True, text=True)
            self.assertIn("GUI_TASKS_PASS", done.stdout, done.stdout + done.stderr)


if __name__ == "__main__":
    unittest.main()
