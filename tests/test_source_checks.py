#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Host tests for the Setup rows of a build from source: the app cannot do that
build on Windows, so nothing there may ask for its programs."""
import os
import sys
import unittest
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "engine"))

import engine_core as core  # noqa: E402
import engine_doctor as doctor  # noqa: E402
import engine_tools as tools  # noqa: E402

SOURCE_ROWS = {"devkitpro", "make", "cmake", "ninja"}
HINTS = ("runtime", "settings_app", "settings_app_elsewhere")


class SourceChecks(unittest.TestCase):
    def rows(self, system):
        with mock.patch.object(core, "platform_name", return_value=system), \
                mock.patch.object(core, "REPO", ROOT):
            return {row["id"] for row in doctor.doctor_checks()}

    def hint(self, system, key):
        with mock.patch.object(core, "platform_name", return_value=system):
            return tools.fix_for(key)

    def test_windows_lists_none_of_them(self):
        rows = self.rows("windows")
        self.assertFalse(rows & SOURCE_ROWS)
        self.assertLessEqual({"keys", "runtime", "settings_app", "shader_tools"}, rows)

    def test_linux_and_mac_list_all_of_them(self):
        for system in ("linux", "macos"):
            self.assertLessEqual(SOURCE_ROWS, self.rows(system))

    def test_windows_hints_name_a_button_that_exists(self):
        for key in (*HINTS, "ffmpeg"):
            self.assertIn("press Use It at this app's version", self.hint("windows", key))
        with open(os.path.join(ROOT, "src", "gui", "setup_tab.cpp"), encoding="utf-8") as page:
            self.assertIn('desk::button("Use It"', page.read())

    def test_a_computer_sold_with_16_gb_is_enough(self):
        for size, status in ((12 << 30, "warn"), (int(15.4 * (1 << 30)), "ok"), (16 << 30, "ok")):
            with mock.patch.object(doctor, "total_memory", return_value=size):
                self.assertEqual(doctor._memory()["status"], status)

    def test_hints_name_the_section_only_where_it_is_shown(self):
        for key in HINTS:
            self.assertNotIn("Build PKP2NX Itself", self.hint("windows", key))
            self.assertIn("Use It", self.hint("windows", key))
            for system in ("linux", "macos"):
                self.assertIn("Build PKP2NX Itself", self.hint(system, key))


if __name__ == "__main__":
    unittest.main()
