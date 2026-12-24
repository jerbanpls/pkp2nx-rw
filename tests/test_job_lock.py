#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Host tests for the lock of a shader build: looking whether one runs takes the
lock for a moment, and a build that starts just then waits for it."""
import os
import sys
import tempfile
import threading
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "engine"))

import engine_work as work  # noqa: E402


class JobLock(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.look, self.build = work.JobLock(folder.name), work.JobLock(folder.name)
        self.assertTrue(self.look.acquire())

    def test_a_build_waits_for_a_look(self):
        end = threading.Timer(0.2, self.look.release)
        end.start()
        self.addCleanup(end.join)
        self.assertTrue(self.build.acquire(wait=10))
        self.build.release()

    def test_a_lock_that_stays_is_refused(self):
        self.addCleanup(self.look.release)
        self.assertFalse(self.build.acquire())
        self.assertFalse(self.build.acquire(wait=0.1))


if __name__ == "__main__":
    unittest.main()
