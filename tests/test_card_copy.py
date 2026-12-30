# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""scripts/sdftp.py against an FTP server that fails as a console does, and
against a card folder: whatever happens in the middle of a copy, the card has
the old file or the whole new one, and the next run finishes the copy.

Run: python3 -I tests/test_card_copy.py (made-up files, this computer only)
"""
import contextlib
import importlib.util
import io
import os
import random
import re
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

REPO = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(REPO / "scripts"), str(REPO / "tests")]
import sdftp  # noqa: E402
import card_core  # noqa: E402
import card_ftp  # noqa: E402
from card_core import CardError  # noqa: E402
from card_ftp import FtpWay, connect_from_env  # noqa: E402
from ftp_fixture import FtpCard  # noqa: E402
from o2n_card import LocalCard  # noqa: E402
from sdftp_edit import SETTINGS_KEYS  # noqa: E402
from sdftp_game import SMALL_MAGIC  # noqa: E402
from sdftp_remove import rm_allowed  # noqa: E402

HOME = "/switch/pkp2nx"
TITLE = HOME + "/install/Demo.nsp"
RECEIPT = HOME + "/install/Demo.install.ini"
RECEIPT_GOES = ["STOR %s.part" % RECEIPT, "RNFR %s.part" % RECEIPT, "RNTO " + RECEIPT]


def pack_game():
    spec = importlib.util.spec_from_file_location("pack_game", REPO / "scripts/pack-game.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Case(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="o2n-copy-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.sd = self.tmp / "card"
        self.new = random.Random(1).randbytes(300000)
        self.write("card/switch/pkp2nx/install/Demo.nsp", b"the old title")
        self.write("repo/build/games/Demo.nsp", self.new)
        self.write("dump/exefs/main", b"code")
        self.write("dump/exefs/main.npdm", b"npdm")
        for n in range(5):
            self.write("dump/romfs/a/%d.bin" % n, random.Random(n).randbytes(n * 30000 + 5))
        self.profile = self.write("demo.ini", "name = Demo\nfolder = demo\ntitle_id = 0x0100000000abc000\n"
                                  "exefs = %s\n" % (self.tmp / "dump/exefs"))
        for change in (patch.object(sdftp, "REPO", str(self.tmp / "repo")),
                       patch.object(card_core, "PAUSES", (0,) * 4), patch.dict(os.environ)):
            change.start()
            self.addCleanup(change.stop)
        os.environ.pop("O2N_OUTPUT", None)

    def write(self, name, data):
        path = self.tmp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data if isinstance(data, bytes) else data.encode())
        return path

    def serve(self):
        server = FtpCard(self.sd)
        server.__enter__()
        self.addCleanup(server.__exit__)
        os.environ.update({k: v for k, v in server.environment().items() if k.startswith("O2N_")})
        return server

    def sdftp(self, *words):
        """(exit code, what was printed) of one run."""
        said = io.StringIO()
        with patch.object(sys, "argv", ["sdftp.py", *map(str, words)]), \
                contextlib.redirect_stdout(said), contextlib.redirect_stderr(said):
            try:
                sdftp.main()
                code = 0
            except SystemExit as e:
                code = e.code
            except (OSError, EOFError) as e:
                code = repr(e)
        return code, said.getvalue()

    def on_card(self, path):
        place = self.sd / path.strip("/")
        return place.read_bytes() if place.is_file() else None

    def assert_romfs_whole(self):
        for path in (self.tmp / "dump/romfs").rglob("*.bin"):
            rel = path.relative_to(self.tmp / "dump/romfs").as_posix()
            self.assertEqual(self.on_card(HOME + "/games/demo/base/romfs/" + rel), path.read_bytes(), rel)
        self.assertEqual(list(self.sd.rglob("*.part")), [])


class Ftp(Case):
    def test_a_name_that_can_be_no_address_is_said_in_words(self):
        with patch.dict(os.environ, {"O2N_FTP_HOST": "a" * 80}):
            with self.assertRaisesRegex(CardError, "is not an address"):
                connect_from_env()

    def test_order_of_one_file(self):
        server = self.serve()
        self.assertEqual(self.sdftp("push-nsp", self.profile)[0], 0)
        self.assertEqual(server.changes(), ["STOR %s.part" % TITLE, "DELE " + TITLE,
                                            "RNFR %s.part" % TITLE, "RNTO " + TITLE, *RECEIPT_GOES])
        # The new file was read back in full before the old one went.
        read = server.log.index("RETR %s.part" % TITLE)
        self.assertLess(read, server.log.index("DELE " + TITLE))
        self.assertEqual(self.on_card(TITLE), self.new)
        code, said = self.sdftp("push-nsp", self.profile)
        self.assertEqual((code, len(server.changes())), (0, 7))
        self.assertIn("  same     " + TITLE, said)

    def test_a_cut_copy_goes_on_by_itself(self):
        server = self.serve()
        server.cut = [("STOR", 100000)]
        code, said = self.sdftp("push-nsp", self.profile)
        self.assertEqual((code, self.on_card(TITLE)), (0, self.new), said)
        self.assertIn("resumed at 100000", said)
        self.assertIn("APPE %s.part" % TITLE, server.changes())

    def test_a_connection_that_stays_away_leaves_the_old_file(self):
        server = self.serve()
        server.cut = [("STOR", 100000)] + [("APPE", 1000)] * 4
        code, said = self.sdftp("push-nsp", self.profile)
        self.assertEqual((code, self.on_card(TITLE)), (1, b"the old title"))
        self.assertIn("goes on where it stopped", said)
        code, said = self.sdftp("push-nsp", self.profile)
        self.assertEqual((code, self.on_card(TITLE)), (0, self.new))
        self.assertIn("resumed at 104000", said)

    def test_a_console_that_does_not_answer_after_the_last_byte(self):
        server = self.serve()
        server.silent = [1.5]
        with patch.object(card_ftp, "REPLY_IN", 0.5):
            code, said = self.sdftp("push-nsp", self.profile)
        self.assertEqual((code, self.on_card(TITLE), server.silent), (0, self.new, []), said)
        self.assertIn("connecting again", said)

    def test_a_console_that_does_not_answer_a_cut_transfer(self):
        server = self.serve()
        big = random.Random(7).randbytes(12 << 20)  # only some ranges of it are compared
        self.write("dump/romfs/a/big.bin", big)
        server.silent_cuts = [1.5]
        with patch.object(card_ftp, "CUT_IN", 0.3):
            code, said = self.sdftp("push-romfs", self.profile)
        self.assertEqual((code, server.silent_cuts), (0, []), said)
        self.assertEqual(said.count("connecting again"), 1)
        self.assert_romfs_whole()

    def test_a_stop_between_removing_and_renaming(self):
        server = self.serve()
        os.unlink(self.sd / TITLE.strip("/"))
        self.write("card%s.part" % TITLE, self.new)
        self.assertEqual(self.sdftp("push-nsp", self.profile)[0], 0)
        self.assertEqual(server.changes(), ["RNFR %s.part" % TITLE, "RNTO " + TITLE, *RECEIPT_GOES])
        self.assertEqual(self.on_card(TITLE), self.new)

    def test_half_of_another_file(self):
        self.serve()
        self.write("card%s.part" % TITLE, b"z" * 5000)
        code, said = self.sdftp("push-nsp", self.profile)
        self.assertEqual((code, self.on_card(TITLE), self.on_card(TITLE + ".part")),
                         (0, self.new, None), said)

    def test_game_data_over_a_bad_connection(self):
        server = self.serve()
        server.cut = [("STOR", 1000), ("APPE", 3000), ("STOR", 50000), ("APPE", 100)]
        code, said = self.sdftp("push-romfs", self.profile)
        self.assertEqual(code, 0, said)
        self.assertEqual(said.count("connecting again"), 4)
        self.assertEqual(server.cut, [])
        self.assert_romfs_whole()
        # The list of what should be there goes before the files.
        first = next(c for c in server.changes() if c.startswith("STOR"))
        self.assertTrue(first.endswith("/romfs.o2n-expect.part"), first)

    def test_five_failures_stop_and_the_next_run_finishes(self):
        server = self.serve()
        server.cut = [("STOR", 1000)] + [("APPE", 1)] * 4
        code, said = self.sdftp("push-romfs", self.profile)
        self.assertEqual(code, 1, said)
        self.assertIn("goes on where it stopped", said)
        server.cut = []
        self.assertEqual(self.sdftp("push-romfs", self.profile)[0], 0)
        self.assert_romfs_whole()

    def test_a_full_card_keeps_the_old_file_and_no_half_one(self):
        server = self.serve()
        for answer in ("452 no space", "552 no space"):
            server.refuse = {"STOR": answer}
            code, said = self.sdftp("push-nsp", self.profile)
            self.assertEqual((code, self.on_card(TITLE)), (1, b"the old title"))
            self.assertIn("the SD card is full", said)
        server.refuse, server.cut = {"APPE": "452 no space"}, [("STOR", 100000)]
        code, said = self.sdftp("push-nsp", self.profile)
        self.assertIn("the SD card is full", said)
        self.assertIsNone(self.on_card(TITLE + ".part"))

    def test_a_card_that_fills_up_in_the_middle_of_a_file(self):
        big = random.Random(7).randbytes(24 << 20)  # more than waits in the connection
        self.write("repo/build/games/Demo.nsp", big)
        server = self.serve()
        for answer, tries in (("452 no space", 1), ("552 no space", 1), ("426 write error", 3),
                              ("451 write error", 3), ("550 write error", 3)):
            for room in (0, 5 << 20):
                server.room, server.log[:] = (room, answer), []
                code, said = self.sdftp("push-nsp", self.profile)
                self.assertEqual((code, self.on_card(TITLE)), (1, b"the old title"), said)
                self.assertRegex(said, "the SD card is (probably )?full")
                self.assertIsNone(self.on_card(TITLE + ".part"), answer)
                self.assertLessEqual(said.count("connecting again"), tries - 1, said)
        server.room = None
        self.assertEqual(self.sdftp("push-nsp", self.profile)[0], 0)
        self.assertEqual(self.on_card(TITLE), big)

    def test_a_bad_connection_is_not_taken_for_a_full_card(self):
        server = self.serve()
        server.cut = [("STOR", 100000)] + [("APPE", 0)] * 4
        code, said = self.sdftp("push-nsp", self.profile)
        self.assertIn("goes on where it stopped", said)
        self.assertEqual(self.on_card(TITLE + ".part"), self.new[:100000])

    def test_a_refusal_is_said_in_words(self):
        server = self.serve()
        for verb, command in ("STOR", "push-nsp"), ("MKD", "push-romfs"), ("RNFR", "push-nsp"):
            server.refuse = {verb: "550 read only"}
            code, said = self.sdftp(command, self.profile)
            self.assertEqual(code, 1, said)
            self.assertIn("refused a step (550 read only)", said)
        server.refuse = {"RETR": "550 no"}
        self.write("card%s/games/demo/settings.ini" % HOME, b"x=1\n")
        code, said = self.sdftp("pull-settings", self.profile, self.tmp / "out")
        self.assertEqual(code, 1)
        self.assertIn("refused a step (550 no)", said)

    def test_a_console_that_is_gone_is_said_in_words(self):
        server = self.serve()
        self.write("card%s/games/demo/settings.ini" % HOME, b"x=1\n")
        server.hang_up = {"RETR"}
        code, said = self.sdftp("pull-settings", self.profile, self.tmp / "out")
        self.assertEqual(code, 1, said)
        self.assertIn("the connection to the console broke", said)

    def test_a_server_that_cannot_go_on_with_a_file(self):
        server = self.serve()
        for answer in "500 what", "502 not known":
            self.write("card" + TITLE, b"the old title")
            self.write("card%s.part" % TITLE, self.new[:5000])
            server.refuse = {"APPE": answer}
            code, said = self.sdftp("push-nsp", self.profile)
            self.assertEqual((code, self.on_card(TITLE)), (0, self.new), said)

    def test_a_setting_is_never_written_over_a_file_that_could_not_be_read(self):
        server = self.serve()
        game = HOME + "/games/demo"
        mine = b"render = high\nlog_level = 2\n"
        self.write("card%s/settings.ini" % game, mine)
        for refused in ({"NLST " + game: "450 busy"}, {"NLST " + game: "502 no"},
                        {"SIZE": "502 not known"}, {"SIZE": "451 busy"}):
            server.refuse = refused
            code, said = self.sdftp("set", self.profile, "log_level=3")
            self.assertEqual((code, self.on_card(game + "/settings.ini")), (1, mine), said)
            self.assertIn("could not tell what is at", said)
        self.assertEqual(server.changes(), [])
        # A server that answers so for a folder that is not there.
        server.refuse = {"NLST " + game: "450 no such folder"}
        shutil.rmtree(self.sd / game.strip("/"))
        card = FtpWay(connect_from_env)
        self.addCleanup(card.close)
        self.assertEqual(card.list(game), [])
        server.refuse = {}
        self.assertEqual(self.sdftp("set", self.profile, "log_level=3")[0], 0)
        self.assertEqual(self.on_card(game + "/settings.ini"), b"log_level = 3\n")

    def test_settings_are_never_lost_by_a_cut(self):
        server = self.serve()
        ini = HOME + "/games/demo/settings.ini"
        mine, wanted = b"render = 960x540\nlog_level = 2\n", b"render = 960x540\nlog_level = 3\n"
        self.write("card" + ini, mine)
        self.write("card%s.new" % ini, b"half of an old sa")
        # The connection goes for good before each step that changes the card.
        for step in range(20):
            for left in self.sd.rglob("settings.ini*"):
                left.unlink()
            self.write("card" + ini, mine)
            self.write("card%s.new" % ini, b"half of an old sa")
            changes, run = [], server.finish_change
            server.finish_change = lambda line: changes.append(line) or len(changes) <= step
            code, said = self.sdftp("set", self.profile, "log_level=3")
            server.finish_change = run
            # What the console finds at its next start (include/o2n/wholefile.h).
            kept = self.on_card(ini) or self.on_card(ini + ".new")
            self.assertIn(kept, (mine, wanted), (step, changes))
            pulled = self.tmp / "pulled"
            self.assertEqual(self.sdftp("pull-settings", self.profile, pulled)[0], 0)
            self.assertEqual((pulled / "settings.ini").read_bytes(), kept)
            self.assertEqual(self.sdftp("set", self.profile, "log_level=3")[0], 0)
            self.assertEqual(self.on_card(ini), wanted, step)
            if not code:
                break
        self.assertGreater(step, 3)

    def test_set_goes_on_with_what_a_cut_save_of_the_console_left(self):
        ini = HOME + "/games/demo/settings.ini"
        for way in (), ("--via", self.sd):
            if not way:
                self.serve()
            self.write("card%s.new" % ini, b"render = 960x540\n")
            (self.sd / ini.strip("/")).unlink(missing_ok=True)
            self.assertEqual(self.sdftp(*way, "set", self.profile, "log_level=3")[0], 0)
            self.assertEqual(self.on_card(ini), b"render = 960x540\nlog_level = 3\n")
            self.assertIsNone(self.on_card(ini + ".new"))

    def test_an_empty_file(self):
        self.serve()
        self.write("dump/romfs/a/empty.bin", b"")
        code, said = self.sdftp("push-romfs", self.profile)
        self.assertEqual(code, 0, said)
        self.assert_romfs_whole()

    def test_a_pack_has_no_index_until_it_is_whole(self):
        shutil.copytree(REPO / "tools/host", self.tmp / "repo/tools/host",
                        ignore=shutil.ignore_patterns("__pycache__"))
        server = self.serve()
        pack = HOME + "/games/demo/base/romfs.o2n-pack"
        self.assertEqual(self.sdftp("push-romfs", self.profile, "--pack")[0], 0)
        self.write("dump/romfs/a/more.bin", b"m" * 90000)
        server.cut = [("STOR", 10), *[("APPE", 10)] * 4]
        self.assertEqual(self.sdftp("push-romfs", self.profile, "--pack")[0], 1)
        self.assertIsNone(self.on_card(pack + "/index"))
        self.assertEqual(self.sdftp("push-romfs", self.profile, "--pack")[0], 0)
        self.assertEqual(self.on_card(pack + "/index"),
                         (self.tmp / "dump/romfs.o2n-pack/index").read_bytes())
        self.assertEqual(self.on_card(pack + "/0"), (self.tmp / "dump/romfs.o2n-pack/0").read_bytes())

    def test_an_update_that_cannot_be_parked_stops_before_the_copy(self):
        folder = self.tmp / "two"
        self.write("two/profile.ini", "name = Demo\nfolder = demo\ntitle_id = 0x0100000000abc000\n")
        self.write("two/local.ini", "exefs = %s\n" % (self.tmp / "dump/exefs"))
        (folder / "versions/5").mkdir(parents=True)
        (folder / "versions/9").mkdir()
        self.write("card%s/games/demo/updates/5/exefs/main" % HOME, b"other")
        server = self.serve()
        server.refuse = {"RNFR": "550 no"}
        code, said = self.sdftp("push-code", folder)
        self.assertEqual(code, 1)
        self.assertIn("cannot rename %s/games/demo/updates/5 to 5.off" % HOME, said)
        self.assertFalse([c for c in server.changes() if c.startswith("STOR")])
        server.refuse = {}
        self.assertEqual(self.sdftp("push-code", folder)[0], 0)
        self.assertEqual(self.on_card(HOME + "/games/demo/updates/5.off/exefs/main"), b"other")
        self.assertEqual(self.on_card(HOME + "/games/demo/updates/9/exefs/main"), b"code")

    def test_a_cut_between_code_and_data_leaves_one_update_in_use(self):
        """The other update steps aside first: its data is never beside the new code."""
        folder = self.tmp / "two"
        self.write("two/profile.ini", "name = Demo\nfolder = demo\ntitle_id = 0x0100000000abc000\n")
        self.write("two/local.ini", "exefs = %s\n" % (self.tmp / "dump/exefs"))
        (folder / "versions/5").mkdir(parents=True)
        (folder / "versions/9").mkdir()
        updates = self.sd / ("%s/games/demo/updates" % HOME).lstrip("/")
        self.write("card%s/games/demo/updates/5/exefs/main" % HOME, b"other")
        self.write("card%s/games/demo/updates/5/romfs/a/0.bin" % HOME, b"other")
        for part in ("push-code", "push-romfs"):
            code, said = self.sdftp("--via", self.sd, part, folder)
            self.assertEqual(code, 0, said)
            self.assertEqual(sorted(p.name for p in updates.iterdir()), ["5.off", "9"], part)
        self.assertEqual((updates / "5.off/romfs/a/0.bin").read_bytes(), b"other")
        self.assertTrue((updates / "9/romfs/a/0.bin").is_file())


class WorkFolders(Case):
    def test_only_old_ones_of_the_same_step_go(self):
        for name in "o2n-part-old", "o2n-part-new", "o2n-card-old", "mine":
            (self.tmp / "work" / name).mkdir(parents=True)
            if name != "o2n-part-new":
                os.utime(self.tmp / "work" / name, (1, 1))
        with card_core.work_folder("o2n-part-", self.tmp / "work") as folder:
            self.assertTrue(os.path.isdir(folder))
        self.assertEqual(sorted(os.listdir(self.tmp / "work")),
                         ["mine", "o2n-card-old", "o2n-part-new"])


class Folder(Case):
    def test_a_remade_file_of_the_same_size(self):
        """A shader pack that was built again often has the size of the one before."""
        old, new = b"a" * 200000, b"a" * 100000 + b"b" + b"a" * 99999
        local = self.write("repo/pack", old)
        card = LocalCard(str(self.sd))
        card.put(str(local), HOME + "/pack", quiet=True)
        self.write("repo/pack", new)
        card.put(str(local), HOME + "/pack", quiet=True, remade=True)
        self.assertEqual((self.sd / "switch/pkp2nx/pack").read_bytes(), new)

    def small_pack(self, version, before=None, kit_for=b"new", runs=b"new"):
        """What is on a card with a plain pack after a copy of a small one."""
        game = "card%s/games/demo/" % HOME
        code = "card/atmosphere/contents/0100000000abc000/exefs/main"
        self.write(game + "shaders.pack", b"O2NSHPK1" + b"plain" * 9)
        self.write(game + "shaders.1.pack", b"O2NSHPK1" + b"more" * 9)
        self.write(code, b"\0" * 0x40 + runs.ljust(32, b"\0"))
        if before:  # what the updater on the console keeps for Rescue
            kit = "card/switch/PKP2NX-Rescue/"
            self.write(kit + "inventory", "rescue-v1 t g m - 21 %s %s\n0 9 - -\n" % ("0" * 16, kit_for.ljust(8, b"\0").hex()))
            self.write(kit + "original-1.bin", b"NRO0\0PKP2NX %s\0" % before)
        if version:
            self.write(game + "logs/runtime-version.txt",
                       "%s %s\n" % (version, b"new".ljust(8, b"\0").hex()))
        with open(self.profile, "a") as f:
            f.write("shader_pack = %s\n" % self.write("work/shaders.pack", SMALL_MAGIC + b"small" * 9))
        code, said = self.sdftp("--via", self.sd, "push-pack", self.profile)
        self.assertEqual(code, 0, said)
        there = (self.on_card(HOME + "/games/demo/shaders.pack"),
                 self.on_card(HOME + "/games/demo/shaders.1.pack"))
        return there, said

    def keeps(self, told, *args, **named):
        there, said = self.small_pack(*args, **named)
        self.assertEqual([p and p[:8] for p in there], [b"O2NSHPK1"] * 2, said)
        self.assertIn(told, said)

    def test_a_part_is_shown_under_the_name_of_its_file(self):
        card = LocalCard(str(self.sd))
        with patch.object(card, "progress", wraps=card.progress) as shown:
            for path in ("/switch/pkp2nx/big.bin/0", "/switch/pkp2nx/small.bin"):
                card.put(str(self.tmp / "dump/romfs/a/1.bin"), path)
        self.assertEqual([call.args[0] for call in shown.call_args_list], ["big.bin", "small.bin"])

    def test_a_small_pack_goes_to_a_version_that_reads_it(self):
        there, said = self.small_pack("PKP1.5")
        self.assertEqual(there, (SMALL_MAGIC + b"small" * 9, None), said)

    def test_a_small_pack_waits_for_a_newer_version(self):
        self.keeps("from before PKP1.5", "PKP1.4.4")

    def test_rebuilt_shaders_go_while_a_small_pack_waits(self):
        self.write("work/shaders.fix.pack", b"O2NSHPK1" + b"fix")
        self.keeps("from before PKP1.5", "PKP1.4.4")
        self.assertEqual(self.on_card(HOME + "/games/demo/shaders.fix.pack"), b"O2NSHPK1fix")

    def test_a_small_pack_waits_for_the_first_start(self):
        self.keeps("start the game once", None)

    def test_a_small_pack_waits_while_rescue_has_an_older_version(self):
        self.keeps("PKP2NX Rescue", "PKP1.5", before=b"PKP1.4.4")
        self.keeps("PKP2NX Rescue", "PKP1.5", before=b"no version")

    def test_a_small_pack_goes_when_rescue_has_one_that_reads_it(self):
        self.assertEqual(self.small_pack("PKP1.6", before=b"PKP1.5.1")[0], (SMALL_MAGIC + b"small" * 9, None))

    def test_a_small_pack_goes_when_the_kit_is_of_another_update(self):
        there, said = self.small_pack("PKP1.5", before=b"PKP1.4.4", kit_for=b"other")
        self.assertEqual(there, (SMALL_MAGIC + b"small" * 9, None), said)

    def test_a_small_pack_waits_until_the_copied_version_has_run(self):
        self.keeps("has not run yet", "PKP1.5", runs=b"newer")

    def test_a_card_without_a_pack_gets_a_small_one_at_once(self):
        with open(self.profile, "a") as f:
            f.write("shader_pack = %s\n" % self.write("work/shaders.pack", SMALL_MAGIC + b"small"))
        code, said = self.sdftp("--via", self.sd, "push-pack", self.profile)
        self.assertEqual((code, self.on_card(HOME + "/games/demo/shaders.pack")),
                         (0, SMALL_MAGIC + b"small"), said)

    def test_nothing_outside_the_folder(self):
        self.write("card/secret.txt", b"mine")
        self.write("card/switch/other.nro", b"other")
        for path in ("/secret.txt", HOME + "/../other.nro", HOME + "x/file", HOME, HOME + "/card-id"):
            code, said = self.sdftp("--via", self.sd, "rm", path)
            self.assertEqual(code, 1, path)
            self.assertIn("refusing", said)
        self.assertEqual(self.on_card("/secret.txt"), b"mine")
        self.assertEqual(self.on_card("/switch/other.nro"), b"other")

    def test_a_full_card(self):
        self.write("card%s.part" % TITLE, b"half")
        used = shutil.disk_usage(self.sd)
        with patch.object(shutil, "disk_usage", return_value=used._replace(free=1000)):
            code, said = self.sdftp("--via", self.sd, "push-nsp", self.profile)
        self.assertEqual((code, self.on_card(TITLE)), (1, b"the old title"))
        self.assertIn("the SD card is full", said)
        self.assertIsNone(self.on_card(TITLE + ".part"))
        with patch.object(shutil, "disk_usage", return_value=used._replace(total=0, free=0)):
            self.assertEqual(self.sdftp("--via", self.sd, "push-nsp", self.profile)[0], 0)
        self.assertEqual(self.on_card(TITLE), self.new)

    @unittest.skipIf(os.name == "nt", "links need rights on Windows")
    def test_a_link_out_of_the_card(self):
        outside = self.write("outside/keep.txt", b"keep").parent
        shutil.rmtree(self.sd / "switch/pkp2nx/install")
        os.symlink(outside, self.sd / "switch/pkp2nx/install")
        code, said = self.sdftp("--via", self.sd, "push-nsp", self.profile)
        self.assertEqual(code, 1)
        self.assertIn("card path leaves", said)
        self.assertEqual([p.name for p in outside.iterdir()], ["keep.txt"])

    def test_the_album_with_captures_that_games_saved_themselves(self):
        album = "card/Nintendo/Album/"
        for path in ("2026/01/02/2026010203040500-A.jpg", "2026/01/03/2026010303040500-A.mp4",
                     "Extra/0123ABCD/2026/01/04/2026010403040500-B.jpg", "2026/01/stray.txt",
                     "other/a/b/c.txt"):
            self.write(album + path, path)
        out = self.tmp / "album"
        code, said = self.sdftp("--via", self.sd, "pull-album", out, "--last", "2")
        self.assertEqual((code, sorted(p.name for p in out.iterdir())),
                         (0, ["2026010303040500-A.mp4", "2026010403040500-B.jpg"]), said)
        self.assertEqual(self.sdftp("--via", self.sd, "pull-album", out)[0], 0)
        self.assertEqual(len(list(out.iterdir())), 3)

    def test_removed_settings_do_not_come_back(self):
        ini = "%s/games/demo/settings.ini" % HOME
        for name in ini, ini + ".new", ini + ".part":
            self.write("card" + name, b"x")
        removed = []
        with patch.object(LocalCard, "remove", autospec=True,
                          side_effect=lambda card, path: removed.append(path) or True):
            self.sdftp("--via", self.sd, "rm-game", self.profile, "settings", "--yes")
        # A cut after the first one leaves nothing that the console would take for the settings.
        self.assertEqual(removed, [ini + ".new", ini, ini + ".part"])
        self.assertEqual(self.sdftp("--via", self.sd, "rm-game", self.profile, "settings", "--yes")[0], 0)
        self.assertEqual(list(self.sd.rglob("settings.ini*")), [])

    def test_set_knows_every_setting_of_the_console(self):
        table = re.search(r"k_settings\[\] = \{(.*?)\n\};", (REPO / "src/common/config.c").read_text(),
                          re.DOTALL)
        self.assertEqual(sorted(re.findall(r'SETTING\("(\w+)"', table[1])), sorted(SETTINGS_KEYS))

    def test_a_folder_with_a_number_sign_in_its_name(self):
        dump = self.tmp / "Games #1/dump"
        shutil.copytree(self.tmp / "dump", dump)
        text = self.profile.read_text().replace(str(self.tmp / "dump"), str(dump))
        self.profile.write_text(text.replace("name = Demo", "name = Demo  # a note") +
                                "icon = %s\n" % (dump / "my #2.jpg"))
        self.assertEqual(self.sdftp("--via", self.sd, "push-romfs", self.profile)[0], 0)
        self.assert_romfs_whole()
        for prof in sdftp.read_profile(str(self.profile)), pack_game().read_profile(str(self.profile)):
            self.assertEqual((prof["name"], prof["exefs"], prof["icon"]),
                             ("Demo", str(dump / "exefs"), str(dump / "my #2.jpg")))

    def test_the_version_of_a_dump_with_a_number_sign_in_its_path(self):
        self.write("two/profile.ini", "name = Demo\nfolder = demo\ntitle_id = 0x0100000000abc000\n")
        self.write("two/local.ini", "exefs = %s\n" % (self.tmp / "Games #1/updates/5/exefs"))
        for version in "59":
            (self.tmp / "two/versions" / version).mkdir(parents=True)
        self.assertEqual(sdftp.o2n_profile.local_version(str(self.tmp / "two")), 5)

    def test_removing_a_game(self):
        self.assertEqual(self.sdftp("--via", self.sd, "push-romfs", self.profile)[0], 0)
        self.assert_romfs_whole()
        self.write("card%s/games/other/settings.ini" % HOME, b"x")
        before = sorted(self.sd.rglob("*"))
        code, said = self.sdftp("--via", self.sd, "rm-game", self.profile, "all")
        self.assertEqual((code, sorted(self.sd.rglob("*"))), (0, before))  # without --yes: a list
        self.assertEqual(len(re.findall("would remove", said)), 2)
        self.assertEqual(self.sdftp("--via", self.sd, "rm-game", self.profile, "all", "--yes")[0], 0)
        self.assertIsNone(self.on_card(TITLE))
        self.assertEqual([p.name for p in (self.sd / "switch/pkp2nx/games").iterdir()], ["other"])

    def test_removed_game_data_leaves_nothing_behind(self):
        self.assertEqual(self.sdftp("--via", self.sd, "push-romfs", self.profile)[0], 0)
        romfs = "%s/games/demo/base/romfs" % HOME
        self.assertIsNotNone(self.on_card(romfs + ".o2n-expect"))
        self.write("card%s.o2n-expect.part" % romfs, b"x")
        code, said = self.sdftp("--via", self.sd, "rm-game", self.profile, "romfs", "--yes")
        self.assertEqual(code, 0, said)
        self.assertEqual(list(self.sd.rglob("romfs*")), [])
        self.assertFalse((self.sd / romfs.lstrip("/")).parent.exists())

    def test_the_guard_of_removal(self):
        game = HOME + "/games/demo"
        for path in (game, game + "/base/romfs", TITLE, TITLE + ".part", RECEIPT, RECEIPT + ".part"):
            self.assertTrue(rm_allowed(HOME, "demo", "Demo", path), path)
        for path in (HOME, HOME + "/games", game + "2", game + "/../other", game + "/", game + "//x",
                     HOME + "/install", HOME + "/install/Other.nsp", HOME + "/install/Other.install.ini",
                     HOME + "/install/Demo.ini", "/switch"):
            self.assertFalse(rm_allowed(HOME, "demo", "Demo", path), path)
        for folder in ("", ".", "..", "a/b"):
            self.assertFalse(rm_allowed(HOME, folder, "Demo", "%s/games/%s" % (HOME, folder)), folder)
        self.assertFalse(rm_allowed(HOME, "demo", "..", HOME + "/install/...nsp"))


if __name__ == "__main__":
    unittest.main()
