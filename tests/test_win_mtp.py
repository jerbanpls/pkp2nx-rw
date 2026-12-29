# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The card over USB on Windows (scripts/card_winmtp.py) against a stand-in for
o2n-mtp.exe that does the helper's operations in a folder of this computer."""
import contextlib
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO / "scripts"))
import card_winmtp
import o2n_card
import sdftp
from card_core import ROOT_NEW, ROOT_OLD, CardError

NO_WINDOW = 0x08000000
OWN_JOB = 0x01000000
FAILED, NOT_THERE, NOT_ALLOWED, NO_DEVICE = 1, 3, 4, 5


class Refused(Exception):
    """An operation that ends with another exit status than 0."""


class Running:
    """A program that subprocess.Popen started; None as status: it hangs."""

    def __init__(self, status, text="", why=""):
        self.status, self.killed = status, False
        self.stdin, self.stderr = io.StringIO(), io.StringIO(why)
        self.stdout = io.StringIO(text) if status is not None else self

    def __iter__(self):
        threading.Event().wait()

    def wait(self, timeout):
        return self.status

    def kill(self):
        self.killed = True


class Helper:
    """o2n-mtp.exe as src/mtp/main.cpp describes it. `consoles` are its devices:
    {device ID: {storage ID: folder}}."""

    def __init__(self, program):
        self.program = str(program)
        self.consoles = {}
        self.asked = []      # every command line, without the program
        self.stuck = set()   # operations that never end
        self.taken = set()   # names that the console holds without listing them
        self.job = True      # whether a program may leave the app's job
        self.instead = {}    # operation: (exit status, stdout, stderr) to give once

    def __call__(self, command, **options):
        """In the place of subprocess.Popen."""
        program, operation, *args = command
        # No window may flash up over the app, and the helper has to see its end.
        flags = options["creationflags"]
        assert program == self.program and flags & NO_WINDOW and options["encoding"] == "utf-8"
        assert options["stdin"] == subprocess.PIPE
        if flags & OWN_JOB and not self.job:
            raise PermissionError("access denied")
        self.asked.append((operation, *args))
        if operation in self.stuck:
            self.running = Running(None)
            return self.running
        if operation in self.instead:
            return Running(*self.instead.pop(operation))
        try:
            rows = getattr(self, "do_" + operation)(*args) or []
            text = "".join(json.dumps(row, ensure_ascii=False) + "\n" for row in rows)
        except Refused as e:
            status, why = e.args
            return Running(status, "", "o2n-mtp: %s\n" % why)
        return Running(0, text)

    def operations(self):
        return [line[0] for line in self.asked]

    def at(self, device, storage, path, needed=True):
        assert not path.startswith("/")
        there = self.consoles[device][storage] / path
        if needed and not there.exists():
            raise Refused(NOT_THERE, "not on the device: " + path)
        return there

    @staticmethod
    def about(path):
        folder = path.is_dir()
        return {"is_dir": folder, "size": 0 if folder else path.stat().st_size}

    def do_storages(self):
        for device, storages in self.consoles.items():
            for number, folder in storages.items():
                roots = [n for n in ("pkp2nx", "ounce2nx") if (folder / "switch" / n).is_dir()]
                yield {"device_id": device, "device_name": "游戏机", "storage_id": number,
                       "storage_name": "SD Card", "has_switch": (folder / "switch").is_dir(),
                       "has_root": bool(roots), "root": roots[0] if roots else ""}

    def do_list(self, *where):
        folder = self.at(*where, needed=False)
        return [{"name": p.name, **self.about(p)} for p in folder.iterdir()] if folder.is_dir() else []

    def do_stat(self, *where):
        path = self.at(*where, needed=False)
        if path.exists():
            return [{"exists": True, **self.about(path)}]
        return [{"exists": False, "is_dir": False, "size": None}]

    def do_mkdirs(self, *where):
        self.at(*where, needed=False).mkdir(parents=True, exist_ok=True)

    def do_rm(self, *where):
        path = self.at(*where)
        if path.is_dir():
            raise Refused(NOT_THERE, "a folder, not a file")
        path.unlink()

    def do_rmdir(self, *where):
        path = self.at(*where)
        if not path.is_dir() or any(path.iterdir()):
            raise Refused(NOT_THERE, "a file, or not empty")
        path.rmdir()

    def do_get(self, device, storage, path, local):
        shutil.copyfile(self.at(device, storage, path), local)

    def do_put(self, device, storage, path, local, *options):
        assert options[::2] == ("--offset", "--length")
        start, length = map(int, options[1::2])
        target = self.at(device, storage, path, needed=False)
        if path in self.taken or target.exists() or not target.parent.is_dir():
            raise Refused(FAILED, "there already, or no folder for it")
        target.write_bytes(Path(local).read_bytes()[start:start + length])
        return [{"sent": length // 2}, {"sent": length}] if length else []

    def do_rename(self, device, storage, path, name):
        assert "/" not in name
        old = self.at(device, storage, path)
        if (old.parent / name).exists():
            raise Refused(FAILED, "the device already has " + name)
        old.rename(old.parent / name)


class WindowsUsb(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)
        program = self.tmp / "repo/external/bin/o2n-mtp.exe"
        program.parent.mkdir(parents=True)
        program.touch()
        self.helper = Helper(program)
        for patch in (mock.patch.object(subprocess, "Popen", self.helper),
                      mock.patch.object(subprocess, "CREATE_NO_WINDOW", NO_WINDOW, create=True)):
            patch.start()
            self.addCleanup(patch.stop)
        self.addCleanup(o2n_card.use_root, mock.Mock(root_hint=o2n_card.ROOT))

    def storage(self, *folders, device="console", number="s1"):
        """Plugs in a storage with these folders; returns where it is here."""
        here = self.tmp / device / number
        here.mkdir(parents=True)
        for folder in folders:
            (here / folder).mkdir(parents=True)
        self.helper.consoles.setdefault(device, {})[number] = here
        return here

    def connect(self):
        with mock.patch.object(os, "name", "nt"):
            card = o2n_card.open_card("usb", str(self.tmp), repo=str(self.tmp / "repo"))
        self.helper.asked.clear()
        return card

    def ready(self):
        """A card with PKP2NX's folder, and that folder."""
        here = self.storage("switch/pkp2nx")
        return self.connect(), here / "switch/pkp2nx"

    def local(self, data, name="来源.bin"):
        path = self.tmp / name
        path.write_bytes(data)
        return path

    def refuses(self, words):
        return self.assertRaisesRegex(CardError, words)


class Finding(WindowsUsb):
    def test_the_storage_with_our_folder_wins(self):
        self.storage("switch", device="phone")
        self.storage("switch/pkp2nx", number="s2")
        self.storage("DCIM", number="s3")
        card = self.connect()
        self.assertEqual((card.device, card.storage), ("console", "s2"))
        self.assertEqual(card.label, "USB (游戏机 / SD Card)")
        self.assertEqual(o2n_card.ROOT, ROOT_NEW)

    def test_a_new_card_is_known_by_its_switch_folder(self):
        self.storage("DCIM", device="phone")
        self.storage("switch")
        self.assertEqual(self.connect().device, "console")
        self.assertEqual(o2n_card.ROOT, ROOT_NEW)

    def test_the_folder_under_its_old_name(self):
        self.storage("switch/ounce2nx")
        self.connect()
        self.assertEqual(o2n_card.ROOT, ROOT_OLD)

    def test_a_helper_from_before_the_new_name(self):
        row = {"device_id": "d", "device_name": "", "storage_id": "s", "storage_name": "",
               "has_switch": True, "has_root": True}
        self.helper.instead["storages"] = 0, json.dumps(row), ""
        card = self.connect()
        self.assertEqual((o2n_card.ROOT, card.label), (ROOT_OLD, "USB (d / s)"))

    def test_nothing_that_fits(self):
        with self.refuses("no MTP device"):
            self.connect()
        self.storage("DCIM")
        with self.refuses("create the switch folder"):
            self.connect()

    def test_two_that_fit(self):
        self.storage("switch", device="a")
        self.storage("switch", device="b")
        with self.refuses("multiple .* have /switch"):
            self.connect()
        self.storage("switch/pkp2nx", device="c")
        self.storage("switch/pkp2nx", device="d")
        with self.refuses("multiple .* have /switch/pkp2nx"):
            self.connect()

    def test_reconnect_finds_the_new_storage_number(self):
        card, _ = self.ready()
        card.mkdirs(ROOT_NEW + "/games")
        self.helper.consoles.clear()
        there = self.storage("switch/pkp2nx", number="s9")
        card.reconnect()
        card.mkdirs(ROOT_NEW + "/games")  # what was made before does not count any more
        self.assertEqual(card.storage, "s9")
        self.assertTrue((there / "switch/pkp2nx/games").is_dir())

    def test_no_helper(self):
        os.remove(self.helper.program)
        with self.refuses("Windows toolkit.*build-mtp.sh"):
            self.connect()
        self.assertEqual(self.helper.asked, [])

    def test_a_helper_that_does_not_start(self):
        with mock.patch.object(subprocess, "Popen", side_effect=OSError("blocked")), \
                self.refuses("Windows MTP storages: blocked"):
            self.connect()

    def test_the_command_line_tool_takes_this_way(self):
        self.storage("switch/pkp2nx")
        for words, way in ((["--via", "usb"], "ftp"), (["--via", "mtp"], "ftp"), ([], "usb")):
            seen = []
            with self.subTest(words=words, way=way), mock.patch.object(os, "name", "nt"), \
                    mock.patch.object(sdftp, "REPO", str(self.tmp / "repo")), \
                    mock.patch.dict(os.environ, O2N_VIA=way), \
                    mock.patch.dict(sdftp.COMMANDS, ls=lambda card, args: seen.append((card, args))), \
                    mock.patch.object(sys, "argv", ["sdftp.py", *words, "ls"]):
                sdftp.main()
                (card, args), = seen
                self.assertIsInstance(card, o2n_card.WinMtpCard)
                self.assertEqual(args, [])


class Reading(WindowsUsb):
    def test_folders_and_files(self):
        card, here = self.ready()
        (here / "games").mkdir()
        (here / "文件.bin").write_bytes(b"four")
        self.assertEqual(card.list(ROOT_NEW), ["games", "文件.bin"])
        self.assertEqual(card.list(ROOT_NEW + "/none"), [])
        for name, exists, folder, size in (("games", True, True, None), ("文件.bin", True, False, 4),
                                           ("none", False, False, None)):
            with self.subTest(name):
                path = ROOT_NEW + "/" + name
                self.assertEqual((card.exists(path), card.is_dir(path), card.size(path)),
                                 (exists, folder, size))

    def test_contents(self):
        card, here = self.ready()
        (here / "a.bin").write_bytes(b"middle")
        self.assertEqual(card.read(ROOT_NEW + "/a.bin"), b"middle")
        self.assertIsNone(card.read(ROOT_NEW + "/none"))
        with self.refuses("Windows MTP get: .*not on the device"):
            card.get(ROOT_NEW + "/none", self.tmp / "x")

    def test_only_a_full_check_reads_the_file_back(self):
        card, here = self.ready()
        (here / "a.bin").write_bytes(b"middle")
        local = self.local(b"<<middle>>")
        for start, full, same in ((2, True, True), (1, True, False), (1, False, True)):
            self.helper.asked.clear()
            with self.subTest(start=start, full=full):
                self.assertEqual(card.holds(local, start, 6, ROOT_NEW + "/a.bin", full), same)
                self.assertEqual("get" in self.helper.operations(), full)

    def test_answers_that_make_no_sense(self):
        card, _ = self.ready()
        for text, words in (("{", "invalid Windows MTP stat response"), ("[1]", "a JSON object on each"),
                            ('{"size": 3}', "invalid Windows MTP stat"), ("", "invalid Windows MTP stat")):
            self.helper.instead["stat"] = 0, text, ""
            with self.subTest(text), self.refuses(words):
                card.exists(ROOT_NEW)

    def test_a_usb_app_that_answers_no_more(self):
        card, _ = self.ready()
        self.helper.instead["get"] = FAILED, "", "cannot open the file on the device (0x80070079)"
        with self.refuses("stopped answering. Close the USB file transfer app .* open it again"):
            card.get(ROOT_NEW + "/a", self.tmp / "x")

    def test_failures_are_told(self):
        card, _ = self.ready()
        for status, said, words in ((NO_DEVICE, "no MTP device\n", "list: no MTP device$"),
                                    (NOT_ALLOWED, "access denied", "list: access denied"),
                                    (NOT_THERE, "gone", "list: gone"),
                                    (77, " ", "list: helper exited 77")):
            self.helper.instead["list"] = status, "", said
            with self.subTest(status), self.refuses(words):
                card.list(ROOT_NEW)


class Writing(WindowsUsb):
    def put(self, card, *args, **options):
        with contextlib.redirect_stdout(io.StringIO()):
            return card.put(*args, **options)

    def test_a_part_of_a_file_in_the_safe_order(self):
        card, here = self.ready()
        (here / "文件.bin").write_bytes(b"old one")
        (here / "文件.bin.part").write_bytes(b"left by a copy that stopped")
        self.assertEqual(self.put(card, self.local(b"0123456789"), ROOT_NEW + "/文件.bin", base=3, size=4), 4)
        self.assertEqual({p.name: p.read_bytes() for p in here.iterdir()}, {"文件.bin": b"3456"})
        self.assertEqual([o for o in self.helper.operations() if o != "stat"],
                         ["list", "mkdirs", "rm", "put", "rename", "rename", "rm"])
        # The old file goes last: the console may be slow after it.
        self.assertEqual(self.helper.asked[-1][1:], ("console", "s1", "switch/pkp2nx/文件.bin.old"))

    def test_a_copy_that_arrives_wrong_leaves_the_old_file(self):
        card, here = self.ready()
        (here / "a.bin").write_bytes(b"old one")
        self.helper.instead["put"] = 0, "", ""
        with self.refuses("verification failed"):
            self.put(card, self.local(b"new"), ROOT_NEW + "/a.bin")
        self.assertEqual({p.name: p.read_bytes() for p in here.iterdir()}, {"a.bin": b"old one"})

    def test_a_console_that_fell_asleep(self):
        card, here = self.ready()
        (here / "a.bin").write_bytes(b"old one")
        big = self.local(b"")
        os.truncate(big, 3_000_000_000)  # a sparse file: no byte of it is read
        self.helper.stuck = {"put"}
        with mock.patch.object(card_winmtp, "ANSWER_IN", 0.2), \
                mock.patch.object(card_winmtp, "SLOWEST", 1e13), \
                self.refuses("Windows MTP put: the console stopped answering"):
            self.put(card, big, ROOT_NEW + "/a.bin")
        self.assertTrue(self.helper.running.killed)
        self.assertEqual({p.name: p.read_bytes() for p in here.iterdir()}, {"a.bin": b"old one"})

    def test_a_name_the_console_still_holds(self):
        card, here = self.ready()
        part = "switch/pkp2nx/a.bin%s.part"
        for held, words in ((["", ".2"], None), (["", ".2", ".3"], "open it again, and try again")):
            self.helper.taken = {part % n for n in held}
            with self.subTest(held=held):
                if words:
                    with self.refuses(words):
                        self.put(card, self.local(b"newer"), ROOT_NEW + "/a.bin", full=True)
                else:
                    self.put(card, self.local(b"new"), ROOT_NEW + "/a.bin")
                self.assertEqual({p.name: p.read_bytes() for p in here.iterdir()}, {"a.bin": b"new"})

    def test_a_file_stuck_at_its_first_byte_has_one_more_try(self):
        card, here = self.ready()
        stuck = FAILED, "", "cannot write the file on the device (0x80070079)"
        for times, moved, words, tries in ((1, 0, None, 2), (2, 0, "stopped answering. Close the", 2),
                                           (1, 4, "stopped answering. Close the", 1)):
            answers, ask = [stuck] * times, card.ask
            self.helper.asked.clear()

            def once(operation, *args, answers=answers, ask=ask, moved=moved, **options):
                if operation != "put" or not answers:
                    return ask(operation, *args, **options)
                if moved:
                    options["sent"](moved)
                self.helper.instead["put"] = answers.pop()
                try:
                    return ask(operation, *args, **options)
                finally:
                    self.helper.instead.pop("put", None)
            with self.subTest(times=times, moved=moved), mock.patch.object(card, "ask", once):
                data = b"new" * (times + moved)
                if words:
                    with self.refuses(words):
                        self.put(card, self.local(data), ROOT_NEW + "/a.bin")
                else:
                    self.put(card, self.local(data), ROOT_NEW + "/a.bin")
                    self.assertEqual([p.name for p in here.iterdir()], ["a.bin"])
                self.assertEqual(self.helper.operations().count("put"), tries)

    def test_what_cut_copies_left_goes(self):
        card, here = self.ready()
        for name in "a.bin", "a.bin.part", "a.bin.2.part", "a.bin.old", "b.bin.part":
            (here / name).write_bytes(b"left")
        self.put(card, self.local(b"new"), ROOT_NEW + "/a.bin")
        self.assertEqual(sorted(p.name for p in here.iterdir()), ["a.bin", "b.bin.part"])

    def test_a_copy_cut_between_its_renames(self):
        card, here = self.ready()
        (here / "a.bin.old").write_bytes(b"old one")
        (here / "a.bin.part").write_bytes(b"new")
        self.helper.instead["put"] = FAILED, "", "no"
        self.helper.taken = {"switch/pkp2nx/a.bin%s.part" % n for n in ("", ".2", ".3")}
        with self.refuses("put"):
            self.put(card, self.local(b"new"), ROOT_NEW + "/a.bin")
        self.assertEqual((here / "a.bin").read_bytes(), b"old one")

    def test_an_old_file_that_does_not_go_is_no_failure(self):
        card, here = self.ready()
        (here / "a.bin").write_bytes(b"old one")
        self.helper.instead["rm"] = FAILED, "", "busy"
        self.put(card, self.local(b"new"), ROOT_NEW + "/a.bin")
        self.assertEqual((here / "a.bin").read_bytes(), b"new")
        self.put(card, self.local(b"newer"), ROOT_NEW + "/a.bin")
        self.assertEqual([p.name for p in here.iterdir()], ["a.bin"])

    def test_a_failure_far_into_a_file_is_not_tried_again(self):
        card, _ = self.ready()
        big = self.local(b"")
        os.truncate(big, 100 << 20)
        self.helper.instead["put"] = FAILED, '{"sent": %d}\n' % (50 << 20), "unplugged"
        with self.refuses("unplugged"):
            self.put(card, big, ROOT_NEW + "/a.bin")
        self.assertEqual(self.helper.operations().count("put"), 1)

    def test_the_settings_wait_where_the_console_looks(self):
        card, here = self.ready()
        (here / "settings.ini").write_bytes(b"old one")
        self.put(card, self.local(b"new"), ROOT_NEW + "/settings.ini")
        renames = [line[-1] for line in self.helper.asked if line[0] == "rename"]
        self.assertEqual(renames, ["settings.ini.new", "settings.ini"])

    def test_the_rescue_app(self):
        card, here = self.ready()
        folder = here.parent / "PKP2NX-Rescue"
        for data in b"one", b"two!":
            with contextlib.redirect_stdout(io.StringIO()):
                o2n_card.put_rescue(card, self.local(data))
            found = [p for p in here.parent.rglob("*.nro*")]
            self.assertEqual([p.read_bytes() for p in found], [data], folder)

    def test_a_job_that_keeps_its_programs(self):
        self.helper.job = False
        card, here = self.ready()
        self.put(card, self.local(b"new"), ROOT_NEW + "/a.bin")
        self.assertEqual((here / "a.bin").read_bytes(), b"new")

    def test_progress_inside_a_file(self):
        card, _ = self.ready()
        progress = mock.Mock()
        card.send(self.local(b"12345678"), 0, 8, ROOT_NEW + "/a.part", progress)
        self.assertEqual([c.args[0] for c in progress.call_args_list], [0, 4, 4])

    def test_a_console_that_takes_nothing_is_told_early(self):
        card, _ = self.ready()
        start = card.start

        def slow(words):
            helper = start(words)
            lines = list(helper.stdout)

            def later():
                for line in lines:
                    time.sleep(0.15)
                    yield line
            helper.stdout = later()
            return helper
        progress = mock.Mock()
        with mock.patch.object(card, "start", slow), mock.patch.object(card_winmtp, "QUIET", 0.05):
            card.send(self.local(b"12345678"), 0, 8, ROOT_NEW + "/a.part", progress)
        self.assertGreaterEqual(progress.quiet.call_count, 1)
        self.assertEqual([c.args[0] for c in progress.call_args_list], [0, 4, 4])

    def test_an_empty_file(self):
        card, here = self.ready()
        progress = mock.Mock()
        card.send(self.local(b""), 0, 0, ROOT_NEW + "/none.part", progress)
        progress.assert_called_once_with(0)
        self.assertEqual((here / "none.part").read_bytes(), b"")

    def test_a_folder_is_made_once_until_it_may_be_gone(self):
        card, here = self.ready()
        inner = ROOT_NEW + "/a/b"
        card.mkdirs(inner)
        card.mkdirs(inner)
        self.assertEqual(self.helper.operations(), ["mkdirs"])
        card.rename(ROOT_NEW + "/a", ROOT_NEW + "/-c")
        card.mkdirs(inner)
        self.assertTrue((here / "-c/b").is_dir() and (here / "a/b").is_dir())
        self.assertTrue(card.rmdir(inner))
        card.mkdirs(inner)
        self.assertTrue((here / "a/b").is_dir())

    def test_removing_tells_whether_something_went(self):
        card, here = self.ready()
        (here / "full/of").mkdir(parents=True)
        (here / "a.bin").touch()
        for take, name, went in ((card.remove, "full", False), (card.rmdir, "full", False),
                                 (card.rmdir, "a.bin", False), (card.remove, "none", False),
                                 (card.remove, "a.bin", True), (card.rmdir, "full/of", True)):
            with self.subTest(name, way=take.__name__):
                self.assertIs(take(ROOT_NEW + "/" + name), went)
        self.helper.instead["rm"] = NOT_ALLOWED, "", "access denied"
        with self.refuses("rm: access denied"):
            card.remove(ROOT_NEW + "/a.bin")

    def test_a_tree_goes_from_its_leaves_down(self):
        card, here = self.ready()
        (here / "games/x/deep").mkdir(parents=True)
        (here / "games/x/deep/save").touch()
        gone, game = [], ROOT_NEW + "/games/x"
        card.remove_tree(game, gone.append)
        self.assertEqual(gone, [game + "/deep/save", game + "/deep", game])
        self.assertEqual([p.name for p in here.rglob("*")], ["games"])
        card.remove_tree(game, gone.append)  # nothing there is no error
        self.assertEqual(len(gone), 3)

    def test_nothing_outside_the_folder(self):
        card, _ = self.ready()
        local, outside = self.local(b"x"), "/switch/other/a"
        for name, args in (("remove", [outside]), ("rmdir", [outside]), ("mkdirs", [outside]),
                           ("rename", [outside, outside + "b"]), ("remove_tree", [outside]),
                           ("rename", [ROOT_NEW + "/a", outside]),
                           ("send", [local, 0, 1, ROOT_NEW + "/../a", mock.Mock()])):
            with self.subTest(name), self.refuses("outside"):
                getattr(card, name)(*args)
        self.assertEqual(self.helper.asked, [])

    def test_a_rename_stays_in_its_folder(self):
        card, _ = self.ready()
        with self.refuses("in one folder"):
            card.rename(ROOT_NEW + "/a", ROOT_NEW + "/b/a")


if __name__ == "__main__":
    unittest.main()
