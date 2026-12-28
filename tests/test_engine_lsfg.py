# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The app's side of the LSFG cache (tools/engine/engine_lsfg.py) with made-up
tools: what the player is told, and that no work folder is left over."""
import contextlib
import errno
import os
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/engine"))
import engine_lsfg as lsfg  # noqa: E402

core = lsfg.core
KEY = "a" * 64
PREP = """#!/bin/sh
mkdir "$4/%s" && echo m > "$4/%s/manifest.bin" && echo k > "$4/key.txt"
echo "cache: $4/%s"
""" % (KEY, KEY, KEY)


@unittest.skipIf(os.name == "nt", "the made-up tools are shell scripts")
class Lsfg(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.dir = Path(temp.name)
        self.private = self.dir / "private"
        self.private.mkdir()
        self.dll = self.dir / "Lossless.dll"
        self.dll.write_bytes(b"MZ")
        self.log = []
        for name, value in (("REPO", str(self.dir)),
                            ("emit", lambda kind, **said: self.log.append(said.get("text")))):
            patch = mock.patch.object(core, name, value)
            patch.start()
            self.addCleanup(patch.stop)
        self.tool("o2n-lsfg-prep", PREP)
        self.tool("o2n-lsfg-verify", "#!/bin/sh\necho 2 100\n")

    def tool(self, name, text):
        path = self.dir / "external/bin" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        os.chmod(path, 0o755)

    def fails(self, *args):
        with self.assertRaises(core.Failure) as caught:
            lsfg.cmd_lsfg_preview(list(args))
        return caught.exception

    def test_the_programs_end_in_exe_on_windows_only(self):
        for system, end in ("posix", ""), ("nt", ".exe"):
            with self.subTest(system=system), mock.patch.object(lsfg, "os", SimpleNamespace(name=system)):
                program = lsfg._tool("o2n-lsfg-prep")
            self.assertEqual(program.name, "o2n-lsfg-prep" + end)

    def test_a_missing_program_is_said(self):
        (self.dir / "external/bin/o2n-lsfg-prep").unlink()
        self.assertEqual(self.fails("dll", str(self.dll)).code, "lsfg_prep")

    def test_only_the_last_cache_stays(self):
        own = self.private / "lsfg-12345678"  # named alike, but not ours
        own.mkdir()
        (own / "notes.txt").write_text("mine")
        first = lsfg.cmd_lsfg_preview(["dll", str(self.dll)])["dir"]
        self.assertEqual(lsfg.cmd_lsfg_preview(["cache", first])["dir"], first)
        second = lsfg.cmd_lsfg_preview(["dll", str(self.dll)])["dir"]
        self.assertEqual(set(self.private.iterdir()), {own, Path(second).parent})

    def test_a_text_with_the_name_of_the_dll(self):
        self.dll.write_bytes(b"no DLL...")
        self.assertEqual(self.fails("dll", str(self.dll)).code, "lsfg_dll")

    def test_a_dll_of_another_version_is_named_as_such(self):
        for number, code in ((131073, "lsfg_version"), (131074, "lsfg_version"),
                             (6, "lsfg_version"), (131075, "lsfg_compile")):
            self.tool("o2n-lsfg-prep",
                      "#!/bin/sh\necho \"$2: prepare failed (error %d)\" >&2\nexit 1\n" % number)
            with self.subTest(error=number):
                self.log.clear()
                self.assertEqual(self.fails("dll", str(self.dll)).code, code)
                self.assertIn("o2n-lsfg-prep: Lossless.dll: prepare failed (error %d)" % number,
                              self.log)
                self.assertEqual(list(self.private.iterdir()), [])

    def test_a_cache_that_fails_the_check_goes(self):
        self.tool("o2n-lsfg-verify", "#!/bin/sh\nexit 1\n")
        self.assertEqual(self.fails("dll", str(self.dll)).code, "lsfg_cache")
        self.assertEqual(list(self.private.iterdir()), [])

    def test_a_locked_card_and_one_that_was_pulled(self):
        sd = core.sdftp()
        folder = self.dir / "card"
        folder.mkdir()
        card = sd.o2n_card.LocalCard(str(folder))

        def refused(sd, card):
            raise PermissionError(errno.EACCES, "Permission denied", str(folder / "switch"))
        for lock, pull, code in ((False, False, "card_error"), (True, False, "card_locked"),
                                 (False, True, "no_card")):
            with self.subTest(code=code), contextlib.ExitStack() as patches:
                patches.enter_context(mock.patch.object(lsfg.cards, "open_card", lambda via: (sd, card)))
                if lock:
                    patches.enter_context(mock.patch("tempfile.TemporaryFile",
                                                     side_effect=OSError(errno.EROFS, "read-only")))
                if pull:
                    folder.rmdir()
                with self.assertRaises(core.Failure) as caught:
                    lsfg.cards.with_card(None, refused)
                self.assertEqual(caught.exception.code, code)

    def test_a_card_that_breaks_off_is_said_in_words(self):
        sd = core.sdftp()
        cards = sd.o2n_card
        stager = lsfg._stager()
        for error, code in ((cards.CardLost("gone"), "lost"), (cards.CardError("no"), "card_error"),
                            (stager.StageError("not whole"), "lsfg_install")):
            def stage(*args, error=error, **more):
                print("said by the copy")
                raise error

            card = cards.LocalCard(str(self.dir))
            with self.subTest(code=code), contextlib.ExitStack() as patches:
                patches.enter_context(mock.patch.object(stager, "stage_lsfg_cache", stage))
                patches.enter_context(mock.patch.object(lsfg.cards, "open_card",
                                                        lambda via: (sd, card)))
                with self.assertRaises(core.Failure) as caught:
                    lsfg.cmd_lsfg_install([str(self.dir)], None)
                self.assertEqual(caught.exception.code, code)
                self.assertIn("said by the copy", self.log)


if __name__ == "__main__":
    unittest.main()
