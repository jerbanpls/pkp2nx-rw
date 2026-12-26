#!/usr/bin/env python3
"""Pokopia 3.0.0 is taken in every layout a dump comes in: the update beside its base game, merged into it, under any
number, with or without DLC, as a NUP or as folders; and a card or work folder an older release made stays in use.

Run: python3 -I tests/test_dump_layouts.py
Made-up files only: modules with a header and the public build IDs of the profile, no game code or data.
"""
import json
import os
import shutil
import struct
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
for d in ("scripts", "tools/engine"):
    sys.path.insert(0, os.path.join(REPO, d))
import o2n_card  # noqa: E402
import o2n_engine as eng  # noqa: E402
import o2n_profile as prof  # noqa: E402
import sdftp  # noqa: E402

V201, V300 = 655360, 720896
OTHER = "11" * 16  # another build: the 1.0.0 base game
PID = 0x0400A3A01EE4C000


def main_id(version):
    return dict(prof.module_ids(os.path.join(REPO, "games", "pokopia"), version))["main"]


def nso(build):
    head = bytearray(0x100)
    head[:4] = b"NSO0"
    head[0x40:0x40 + len(build) // 2] = bytes.fromhex(build)
    return bytes(head)


def npdm():
    b = bytearray(0x200)
    b[:4] = b"META"
    struct.pack_into("<I", b, 0x70, 0x100)
    b[0x100:0x104] = b"ACI0"
    struct.pack_into("<Q", b, 0x110, PID)
    return bytes(b)


def put(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def dump(folder, build, aoc=False):
    """exefs/ and romfs/ in `folder` (and DLC beside them)."""
    put(os.path.join(folder, "exefs", "main"), nso(build))
    put(os.path.join(folder, "exefs", "main.npdm"), npdm())
    put(os.path.join(folder, "romfs", "data.bin"), b"made-up")
    if aoc:
        put(os.path.join(folder, "aoc", "%016x" % (PID + 0x1001), "romfs", "dlc.bin"), b"made-up")
    return folder


class Case(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="o2n-layouts-")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        # A checkout of its own: choosing a dump writes the profile's local.ini.
        repo = os.path.join(self.tmp, "repo")
        shutil.copytree(os.path.join(REPO, "games"), os.path.join(repo, "games"),
                        ignore=shutil.ignore_patterns("local.ini", "copied.json"))
        self.old = (eng.games_dir, eng.nup_tool, os.environ.get("O2N_WORK"), os.environ.get(prof.OUTPUT_ENV))
        eng.games_dir = lambda: os.path.join(repo, "games")
        eng.nup_tool = self.nup_tool
        self.work = os.path.join(self.tmp, "work")
        os.environ["O2N_WORK"] = self.work
        os.environ.pop(prof.OUTPUT_ENV, None)
        self.profile = os.path.join(repo, "games", "pokopia")
        self.b300, self.b201 = main_id(V300), main_id(V201)
        self.addCleanup(self.restore)

    def restore(self):
        eng.games_dir, eng.nup_tool = self.old[:2]
        for k, v in (("O2N_WORK", self.old[2]), (prof.OUTPUT_ENV, self.old[3])):
            os.environ.pop(k, None) if v is None else os.environ.__setitem__(k, v)

    def pick(self, path):
        return eng.cmd_dump_root(["pokopia", path])

    # A stand-in for the extractor: self.packages is what the NUP holds, {number: build}, 0 the base game.
    def nup_tool(self, argv, progress=None, need_zstd=True):
        if argv[0] == "info":
            pk = [{"kind": "update" if n else "base", "version": n, "program_id": "%016x" % PID,
                   "title_id": "%016x" % PID, "bytes": 10, "empty": False} for n in self.packages]
            pk.append({"kind": "addon", "version": 0, "program_id": "", "title_id": "%016x" % (PID + 0x1001),
                       "bytes": 5, "empty": False})
            return {"packages": pk}
        n = int(argv[argv.index("--version") + 1])
        folder = os.path.join(argv[2], "updates", str(n)) if n else os.path.join(argv[2], "base")
        put(os.path.join(folder, "exefs", "main"), nso(self.packages[n]))
        put(os.path.join(folder, "exefs", "main.npdm"), npdm())
        full = "--only" not in argv
        if full:
            put(os.path.join(folder, "romfs", "data.bin"), b"made-up")
            self.full.append(n)
        return {"exefs": os.path.join(folder, "exefs"), "folder": folder, "bytes": 1, "written": 1,
                "version": n, "addons": ["dlc"] if full else []}

    def nup(self, packages):
        self.packages, self.full = packages, []
        path = os.path.join(self.tmp, "game.nup")
        put(path, b"NUP\x01")
        return eng.cmd_nup(["pokopia", path])


class Folders(Case):
    def test_every_place_3_0_0_can_be_in(self):
        for where in ("base", "updates/720896", "updates/983040", "."):
            with self.subTest(where):
                root = os.path.join(self.tmp, "d" + where.replace("/", "-"))
                dump(os.path.join(root, where), self.b300, aoc=True)
                r = self.pick(root)
                self.assertEqual(prof.local_version(self.profile), V300)
                self.assertTrue(r["exefs"].endswith("exefs"))
                self.assertTrue(eng.dump_check(eng.game_info("pokopia"))[0])
                self.assertEqual(len(sdftp.aoc_units_for(r["exefs"], "pokopia")), 1)

    def test_the_base_game_beside_the_update_is_passed_over(self):
        root = os.path.join(self.tmp, "d")
        dump(os.path.join(root, "base"), OTHER)
        dump(os.path.join(root, "updates", str(V300)), self.b300)
        self.assertIn(os.path.join("updates", str(V300)), self.pick(root)["exefs"])
        with self.assertRaises(eng.Failure) as e:  # picked itself, it says why not
            self.pick(os.path.join(root, "base"))
        self.assertIn("3.0.0", str(e.exception))

    def test_both_versions_are_offered(self):
        root = os.path.join(self.tmp, "d")
        dump(os.path.join(root, "base"), self.b300)
        dump(os.path.join(root, "updates", str(V201)), self.b201)
        self.assertEqual(self.pick(root)["version"], V300)
        self.assertEqual([c["version"] for c in eng.dump_choices(eng.game_info("pokopia"))], [V201, V300])
        self.pick(os.path.join(root, "updates", str(V201)))
        self.assertEqual(prof.local_version(self.profile), V201)

    def test_another_build_is_refused_everywhere(self):
        for where in ("base", "updates/720896", "updates/655360", "updates/123", "."):
            with self.subTest(where):
                root = os.path.join(self.tmp, "w" + where.replace("/", "-"))
                dump(os.path.join(root, where), OTHER)
                with self.assertRaises(eng.Failure):
                    self.pick(root)

    def test_a_newer_update_says_what_to_do(self):
        for number, newer in ((V300 + 65536, True), (V201 - 65536, False)):
            with self.subTest(number):
                root = os.path.join(self.tmp, "n%d" % number)
                dump(os.path.join(root, "updates", str(number)), OTHER)
                with self.assertRaises(eng.Failure) as e:
                    self.pick(root)
                self.assertEqual("not supported yet. Stay on version 3.0.0" in str(e.exception), newer)


class Nups(Case):
    def check(self, packages, number, version=V300):
        r = self.nup(packages)
        self.assertEqual((r["versions"], self.full, r["addons"]), ([version], [number], ["dlc"]))
        self.assertEqual(prof.local_version(self.profile), version)
        out = os.path.join(self.tmp, "game")
        kept = [d for _n, d in eng.dump_folders(out) if os.path.isdir(d)]
        self.assertEqual(kept, [os.path.dirname(r["exefs"])])  # nothing of the other packages is left
        shutil.rmtree(out)

    def test_merged(self):
        self.check({0: self.b300}, 0)

    def test_base_and_update(self):
        self.check({0: OTHER, V300: self.b300}, V300)

    def test_update_alone(self):
        self.check({V300: self.b300}, V300)

    def test_another_number(self):
        self.check({0: OTHER, 983040: self.b300}, 983040)

    def test_older_updates_beside_it(self):
        self.check({0: OTHER, 327680: OTHER, V300: self.b300}, V300)

    def test_2_0_1a(self):
        self.check({0: OTHER, V201: self.b201}, V201, V201)

    def test_two_versions_the_newest_is_chosen(self):
        r = self.nup({0: self.b300, V201: self.b201})
        self.assertEqual(r["versions"], [V201, V300])
        self.assertEqual(prof.local_version(self.profile), V300)

    def test_a_folder_with_only_a_nup_is_offered_for_unpacking(self):
        folder = os.path.join(self.tmp, "downloads")
        put(os.path.join(folder, "Pokopia.NUP"), b"made-up")
        put(os.path.join(folder, "._Pokopia.nup"), b"a Mac's note")
        put(os.path.join(folder, "readme.txt"), b"x")
        self.assertEqual(self.pick(folder), {"packed": [{"path": os.path.join(folder, "Pokopia.NUP"), "bytes": 7}]})
        os.remove(os.path.join(folder, "Pokopia.NUP"))
        with self.assertRaises(eng.Failure) as refused:
            self.pick(folder)
        self.assertEqual(refused.exception.code, "no_dump")

    def test_none_of_them(self):
        with self.assertRaises(eng.Failure) as e:
            self.nup({0: OTHER, 327680: OTHER})
        self.assertIn("3.0.0", str(e.exception))
        self.assertNotIn("not supported yet", str(e.exception))
        with self.assertRaises(eng.Failure) as e:
            self.nup({0: OTHER, V300 + 65536: OTHER})
        self.assertIn("not supported yet. Stay on version 3.0.0", str(e.exception))
        self.assertFalse(os.path.exists(os.path.join(self.tmp, "game")))


class OlderRelease(Case):
    """What PKP1.3.2 left, when it called 3.0.0 version 0."""

    def card(self, *folders):
        root = tempfile.mkdtemp(dir=self.tmp)
        for f in folders:
            os.makedirs(os.path.join(root, sdftp.ROOT.strip("/"), "games", "pokopia", f))
        return o2n_card.LocalCard(root)

    def test_folder_on_the_card(self):
        dump(os.path.join(self.tmp, "d", "base"), self.b300)
        self.pick(os.path.join(self.tmp, "d"))
        p = sdftp.read_profile(self.profile)
        new = "updates/%d" % V300
        for there, want in (((), new), (("base",), "base"), (("base.off",), "base"), ((new,), new),
                            (("base", new), new), (("base", new + ".off"), new)):
            with self.subTest(there):
                self.assertEqual(sdftp.card_sub(self.card(*there), p), want)

    def test_parked_folder_comes_back(self):
        dump(os.path.join(self.tmp, "d", "base"), self.b300)
        self.pick(os.path.join(self.tmp, "d"))
        card = self.card("base.off", "updates/%d" % V201)
        sdftp.park_updates(card, self.profile, sdftp.read_profile(self.profile))
        game = sdftp.ROOT + "/games/pokopia"
        self.assertTrue(card.exists(game + "/base"))
        self.assertEqual(card.list(game + "/updates"), ["%d.off" % V201])

    def test_work_folder_and_pack(self):
        self.assertEqual(eng.job_dir("pokopia", V300), os.path.join(self.work, "pokopia", str(V300)))
        os.makedirs(os.path.join(self.work, "pokopia", "0"))
        self.assertEqual(eng.job_dir("pokopia", V300), os.path.join(self.work, "pokopia", "0"))
        self.assertEqual(eng.job_dir("pokopia", V201), os.path.join(self.work, "pokopia", str(V201)))

    def test_copy_record_still_counts(self):
        old = [["version", 0], ["main", 1, 2]]
        self.assertEqual(eng.copied_code_stamp(json.loads(json.dumps(old)), ["main"], "pokopia"),
                         [["version", V300], ["main", 1, 2]])


if __name__ == "__main__":
    unittest.main(verbosity=1)
