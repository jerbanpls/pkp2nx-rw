#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Edits of the game's shaders (tools/shaders/o2n_shb_edit.py) and their place
among the shader_swap replacements."""
import glob
import io
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from types import SimpleNamespace

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "shaders"))
import o2n_shb_swap  # noqa: E402
from o2n_shb_edit import EDIT, EditError, apply_edit, read_edit  # noqa: E402
from o2n_shb_files import pack_glsl  # noqa: E402

SHADER = "void main()\n{\n    a = 1;\n    b = 2;\n    b = 2;\n}\n"


class Edit(unittest.TestCase):
    def test_after_and_replace(self):
        self.assertEqual(apply_edit(SHADER, "# why\n@after {\nc = 0;\n\n@replace a = 1;\na = 3;\n"),
                         "void main()\n{\nc = 0;\na = 3;\n    b = 2;\n    b = 2;\n}\n")

    def test_line_not_there_or_twice(self):
        for anchor in ("a = 9;", "b = 2;"):
            with self.assertRaises(EditError):
                apply_edit(SHADER, "@after %s\nc = 0;\n" % anchor)

    def test_one_line_edited_twice(self):
        with self.assertRaises(EditError):
            apply_edit(SHADER, "@after a = 1;\nc = 0;\n@replace a = 1;\nd = 0;\n")

    def test_bad_files(self):
        for text in ("", "c = 0;\n@after {\n", "@before {\nc;\n", "@after\nc;\n"):
            with self.assertRaises(EditError):
                read_edit(text)

    def test_the_profiles_edits(self):
        for path in glob.glob(os.path.join(ROOT, "games", "**", "*" + EDIT), recursive=True):
            with open(path) as stream:
                new = [line for _step, _anchor, lines in read_edit(stream.read()) for line in lines]
            self.assertEqual(new.count("}"), new.count("{"), path)


class Swap(unittest.TestCase):
    def source(self, edit, olds=("0" * 16,)):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "1" * 16 + EDIT)
            with open(path, "w") as stream:
                stream.write(edit)
            opts = SimpleNamespace(store=SimpleNamespace(
                get=lambda _key, _kind: pack_glsl(SHADER.encode())))
            said = io.StringIO()
            with redirect_stdout(said):
                made = o2n_shb_swap.swap_source(opts, "1" * 16, list(olds), path)
            return made.decode(), said.getvalue()

    def test_edit(self):
        made, said = self.source("@replace a = 1;\na = 3;\n")
        self.assertIn("a = 3;", made)
        self.assertEqual(said, "")

    def test_edit_that_does_not_fit(self):
        made, said = self.source("@after gone;\na = 3;\n")
        self.assertEqual(made, SHADER)
        self.assertIn("does not fit", said)

    def test_edit_of_two_shaders(self):
        with self.assertRaises(SystemExit):
            self.source("@after {\na;\n", olds=("0" * 16, "2" * 16))


if __name__ == "__main__":
    unittest.main()
