# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""scripts/card_mtp.py with a gio that fails now and then: "could not look" is
never taken for "nothing there".

Run: python3 -I tests/test_gio_card.py (made-up files, this computer only)
"""
import contextlib
import io
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(REPO / "scripts")]
import card_mtp  # noqa: E402
import sdftp  # noqa: E402

URI = "mtp://console/SD"
GAME = "switch/pkp2nx/games/demo"


class Gio:
    """In the place of subprocess.run: gio on a folder."""

    def __init__(self, folder):
        self.folder = folder
        self.missing = "File not found"
        self.fails = lambda words: False  # whether gio cannot reach the console for these

    def place(self, word):
        return self.folder / word[len(URI):].strip("/") if word.startswith(URI) else Path(word)

    def __call__(self, command, **options):
        def answer(code, out="", err=""):
            return subprocess.CompletedProcess(command, code, out, err)

        verb, words = command[1], command[2:]
        last = self.place(words[-1])
        if self.fails(command[1:]):
            return answer(2, "", "gio: %s: The connection is closed\n" % words[-1])
        try:
            if verb == "info":
                size = last.stat().st_size
                return answer(0, "attributes:\n  standard::type: %d\n  standard::size: %d\n" % (
                    2 if last.is_dir() else 1, size))
            if verb == "list":
                names = [n for n in os.listdir(last) if "-h" in words or n[0] != "."]
                return answer(0, "".join(n + "\n" for n in names))
            if verb == "mkdir":
                last.mkdir(parents=True, exist_ok=True)
            elif verb == "copy":
                shutil.copyfile(self.place(words[0]), last)
            elif verb == "remove":
                last.rmdir() if last.is_dir() else last.unlink()
            elif verb == "rename":
                old = self.place(words[0])
                if (old.parent / words[1]).exists():
                    return answer(2, "", "gio: exists")
                old.rename(old.parent / words[1])
        except FileNotFoundError:
            return answer(2, "", "gio: %s: %s\n" % (words[-1], self.missing))
        except OSError as e:
            return answer(2, "", "gio: %s: %s\n" % (words[-1], e.strerror))
        return answer(0)


class GioCard(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="o2n-gio-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.sd = self.tmp / "card"
        self.game = self.sd / GAME
        self.game.mkdir(parents=True)
        self.ini = self.game / "settings.ini"
        self.gio = Gio(self.sd)
        change = mock.patch.object(subprocess, "run", self.gio)
        change.start()
        self.addCleanup(change.stop)
        for name in "main", "main.npdm":
            self.write("dump/exefs/" + name, name)
        self.write("two/profile.ini", "name = Demo\nfolder = demo\ntitle_id = 0x0100000000abc000\n")
        self.write("two/local.ini", "exefs = %s\n" % (self.tmp / "dump/exefs"))
        for version in "59":
            (self.tmp / "two/versions" / version).mkdir(parents=True)

    def write(self, name, text):
        path = self.tmp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)

    def sdftp(self, *words):
        said = io.StringIO()
        with mock.patch.object(sys, "argv", ["sdftp.py", "--via", URI, *map(str, words)]), \
                contextlib.redirect_stdout(said), contextlib.redirect_stderr(said):
            try:
                sdftp.main()
                return 0, said.getvalue()
            except SystemExit as e:
                return e.code, said.getvalue()

    def once(self, verb, ending):
        """gio fails the first time that it is asked so."""
        left = [1]

        def fails(words):
            return words[0] == verb and words[-1].endswith(ending) and bool(left) and bool(left.pop())
        self.gio.fails = fails

    def test_settings_that_could_not_be_looked_at_stay(self):
        mine = "render = 960x540\n"
        self.ini.write_text(mine)
        self.once("info", "/settings.ini")
        code, said = self.sdftp("set", self.tmp / "two", "log_level=3")
        self.assertEqual((code, self.ini.read_text()), (1, mine), said)
        self.assertIn("could not tell over USB", said)
        self.assertEqual(self.sdftp("set", self.tmp / "two", "log_level=3")[0], 0)
        self.assertEqual(self.ini.read_text(), mine + "log_level = 3\n")

    def test_another_update_is_parked_or_nothing_is_copied(self):
        self.write("card/%s/updates/5/exefs/main" % GAME, "other")
        self.once("list", "/updates")
        code, said = self.sdftp("push-code", self.tmp / "two")
        self.assertEqual((code, os.listdir(self.game / "updates")), (1, ["5"]), said)
        self.assertEqual(self.sdftp("push-code", self.tmp / "two")[0], 0)
        self.assertEqual(sorted(os.listdir(self.game / "updates")), ["5.off", "9"])

    def test_a_new_card_whatever_the_words_for_nothing_there(self):
        for words in "File not found", "No such file or directory", "Datei nicht gefunden":
            shutil.rmtree(self.sd / "switch")
            (self.sd / "switch").mkdir()
            self.gio.missing = words
            code, said = self.sdftp("set", self.tmp / "two", "log_level=3")
            self.assertEqual((code, self.ini.is_file()), (0, True), said)
            self.assertEqual(self.sdftp("push-code", self.tmp / "two")[0], 0)

    def test_a_file_where_a_folder_could_be(self):
        self.write("card/%s/updates/stray.txt" % GAME, "x")
        code, said = self.sdftp("rm-game", self.tmp / "two", "code", "--yes")
        self.assertEqual((code, os.listdir(self.game / "updates")), (0, ["stray.txt"]), said)

    def test_a_console_that_does_not_answer_ends_the_wait(self):
        def silent(command, timeout=None, **options):
            limits.append((command[1], timeout))
            if timeout:
                raise subprocess.TimeoutExpired(command, timeout)
            return subprocess.CompletedProcess(command, 0, "", "")
        limits = []
        with mock.patch.object(subprocess, "run", silent):
            code, said = self.sdftp("set", self.tmp / "two", "log_level=3")
            card_mtp.gio("copy", "a", "b")
        self.assertEqual(code, 1, said)
        self.assertIn("did not answer over USB", said)
        self.assertEqual((len(limits), limits[-1]), (2, ("copy", None)))


if __name__ == "__main__":
    unittest.main()
