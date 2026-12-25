"""Exercise real Ed25519 and the files emitted by build-switch-update.py."""
import importlib.util
import os
import subprocess
import sys
from unittest.mock import patch
import tempfile
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location("package_update",
    Path(__file__).resolve().parents[1] / "scripts/build-switch-update.py")
u = importlib.util.module_from_spec(spec)
spec.loader.exec_module(u)


class UpdateTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        state = Path(tmp.name)
        card = state / "card"
        card.mkdir()
        subprocess.run([sys.executable, "-I", Path(__file__).with_name("update_fixture.py"), card],
                       check=True)
        changes = patch.multiple(u, STATE=state, OUT=card / "mini",
                                 requirements=lambda: dict(compiler="1"*64, npdm="2"*64, nacp="3"*64))
        changes.start()
        self.addCleanup(changes.stop)

    def test_incompatible_review(self):
        meta = u.json.loads((u.OUT / u.MANIFEST).read_bytes())
        _, game, module = u.profile()
        evidence = dict(game=game, module=module, **u.requirements())
        for field in evidence:
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, "PC needed"):
                u.reviewed_profile(None, None, None, meta, None,
                                   dict(evidence, **{field: "unknown"}), None)

    def test_signed_package(self):
        c = u.crypto()
        keys = u.key_lines((u.STATE / "swupd_key.h").read_text())
        pk = bytes(map(int, keys["updateProdKey"].split(",")))
        msg = (u.OUT / u.MANIFEST).read_bytes()
        sig = (u.OUT / (u.MANIFEST + ".sig")).read_bytes()
        u.verify(c, pk, msg, sig, u.OUT)
        for k, m, s in [(os.urandom(32), msg, sig), (pk, msg, b""),
                        (pk, msg, sig[:-1] + bytes([sig[-1] ^ 1])),
                        (pk, msg[:-1] + bytes([msg[-1] ^ 1]), sig)]:
            with self.assertRaisesRegex(ValueError, "Bad signature"):
                u.verify(c, k, m, s, u.OUT)
        folder = u.STATE / "negative"
        folder.mkdir(exist_ok=True)
        for name in u.FILES:
            (folder / name).write_bytes((u.OUT / name).read_bytes())
        for name in u.FILES:
            data = (u.OUT / name).read_bytes()
            (folder / name).write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
            with self.assertRaisesRegex(ValueError, "Invalid payload"):
                u.verify(c, pk, msg, sig, folder)
            (folder / name).write_bytes(data)


class InstalledGameTest(unittest.TestCase):
    """The game's title and version as the updater and Rescue read them from the card."""
    MODULES = {"base": "ab" * 16, "720896": "cd" * 16}

    def test_title_and_version(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            common = [u.ROOT / "src/common" / (n + ".c") for n in (
                "config", "upscale", "util", "wholefile", "sdroot", "patch", "peek", "bisect", "log",
                "dump")]
            objects = []
            for source in common:
                objects.append(root / (source.stem + ".o"))
                subprocess.run(["cc", "-O1", "-D_GNU_SOURCE", "-I", u.ROOT / "include", "-c", source,
                                "-o", objects[-1]], check=True)
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", u.ROOT / "include",
                            "-I", u.ROOT / "src/settings", u.ROOT / "tests/installed_game.cpp",
                            u.ROOT / "src/settings/installed_game.cpp", *objects, "-o", root / "say"],
                           check=True)
            game = root / "card/games/pokopia"
            game.mkdir(parents=True)

            def say():
                return subprocess.run([root / "say", root / "card"], check=True,
                                      capture_output=True, text=True).stdout

            def dump(sub):
                exefs = game / sub / "exefs"
                exefs.mkdir(parents=True)
                for name in ("rtld", "main", "main.npdm"):
                    (exefs / name).write_bytes(bytes(64) + bytes.fromhex(self.MODULES[Path(sub).name]))

            title = u.re.search(r"^title_id = 0x(\w+)$", (u.ROOT / "games/pokopia/profile.ini").read_text(),
                                u.re.M)[1]
            self.assertEqual(say(), "||0")
            (game / "game.ini").write_text("name = No title\n")
            self.assertEqual(say(), "||0")
            (game / "game.ini").write_text("title_id = 0x%s\n" % title)
            self.assertEqual(say(), title + "||0")
            dump("base")
            self.assertEqual(say(), title + "|%s|0" % self.MODULES["base"])
            (game / "base/romfs").mkdir()
            self.assertEqual(say(), title + "|%s|1" % self.MODULES["base"])
            dump("updates/720896")
            self.assertEqual(say(), title + "|%s|1" % self.MODULES["720896"])
            (game / "updates/720896/exefs/main").write_bytes(b"short")
            self.assertEqual(say(), title + "||1")


class CompilerTest(unittest.TestCase):
    """Which compiler an update names, so that consoles ask for new packs only when due."""
    OLD = "d6b27e346fc30c5b5c565a95f9f13b7395a3ab046724cd8db5602300ba2c2da2"  # PKP1.3 to PKP1.3.2

    def name(self, source_id, changes):
        return u.compiler_of_packs("own", source_id, changes)

    def test_same_modules_same_name(self):
        text = (u.ROOT / "tools/shaders/uam/changes.json").read_text()
        changes = u.json.loads(text)["changes"]
        self.assertEqual(self.name("5b915a8c7a831351", changes), self.OLD)
        self.assertEqual(self.name("ce9331b3ed9f14d2", changes), self.OLD)

    def test_other_modules_other_name(self):
        base = [dict(id="a", rule=[{"glsl": "x"}], program="released"), dict(id="b", rule=[])]
        self.assertEqual(self.name("b", base), "released")
        for rule in ({"rule": [{"glsl": "y"}]}, {}):  # reaches some shaders, or unknown
            changes = base + [dict(id="c", **rule), dict(id="d", rule=[])]
            self.assertEqual(self.name("c", changes), "own")
            self.assertEqual(self.name("d", changes), "own")
        with self.assertRaisesRegex(ValueError, "not in"):
            self.name("e", base)


class RootsTest(unittest.TestCase):
    def test_pinned_roots(self):
        spec = importlib.util.spec_from_file_location("roots",
            Path(__file__).resolve().parents[1] / "scripts/gen-update-roots.py")
        r = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(r)
        found = r.read_header(r.OUT.read_text())
        self.assertEqual(list(found), list(r.PINNED))
        for name, der in found.items():
            self.assertEqual(u.hashlib.sha256(der).hexdigest(), r.PINNED[name], name)
            self.assertEqual(der[0], 0x30, name)  # DER SEQUENCE


class KeyGuardTest(unittest.TestCase):
    """Key handling in a scratch folder; the real private/swupd is never touched."""

    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        with patch.object(u, "STATE", Path(tmp.name)):
            cls.c = u.crypto()

    def setUp(self):
        self.old_umask = os.umask(0o077)
        self.tmp = tempfile.TemporaryDirectory()
        self.state = Path(self.tmp.name)

    def tearDown(self):
        os.umask(self.old_umask)
        self.tmp.cleanup()

    def header(self, test_pk, prod_pk, repo="owner/repo", title="0100000000000000"):
        return u.header_text(test_pk, prod_pk, title, "m", "g", repo)

    def test_prod_needs_flag(self):
        u.load_keys(self.c, self.state, "test")
        with self.assertRaisesRegex(ValueError, "No production key here"):
            u.load_keys(self.c, self.state, "prod")
        self.assertFalse((self.state / "prod.seed").exists())

    def test_flag_creates_once(self):
        u.load_keys(self.c, self.state, "test")
        _, pk, test_pk, prod_pk = u.load_keys(self.c, self.state, "prod", True)
        self.assertEqual(pk, prod_pk)
        self.assertNotEqual(test_pk, prod_pk)
        with self.assertRaisesRegex(ValueError, "already exists"):
            u.load_keys(self.c, self.state, "prod", True)
        self.assertEqual(u.load_keys(self.c, self.state, "prod")[3], prod_pk)

    def test_flag_only_for_prod(self):
        with self.assertRaisesRegex(ValueError, "needs --channel prod"):
            u.load_keys(self.c, self.state, "test", True)

    def test_prod_needs_test_key(self):
        with self.assertRaisesRegex(ValueError, "Missing original test key"):
            u.load_keys(self.c, self.state, "prod", True)

    def test_no_prod_key_means_not_ready(self):
        _, _, test_pk, prod_pk = u.load_keys(self.c, self.state, "test")
        self.assertIsNone(prod_pk)
        text = self.header(test_pk, prod_pk)
        self.assertIn("updateProdReady = false", text)
        self.assertNotIn(",".join(map(str, test_pk)) + "};\nstatic constexpr bool",
                         text)

    def test_header_refuses_key_swap(self):
        _, _, test_pk, _ = u.load_keys(self.c, self.state, "test")
        _, _, _, prod_pk = u.load_keys(self.c, self.state, "prod", True)
        u.write_header(self.state, self.header(test_pk, prod_pk))
        other = os.urandom(32)
        for t, p in ((other, prod_pk), (test_pk, other), (test_pk, None)):
            with self.subTest(), self.assertRaisesRegex(ValueError, "Signing key changed"):
                u.write_header(self.state, self.header(t, p))

    def test_header_allows_other_changes(self):
        _, _, test_pk, _ = u.load_keys(self.c, self.state, "test")
        u.write_header(self.state, self.header(test_pk, None))
        _, _, _, prod_pk = u.load_keys(self.c, self.state, "prod", True)
        u.write_header(self.state, self.header(test_pk, prod_pk))  # first prod key
        u.write_header(self.state, self.header(test_pk, prod_pk, repo="o/r2", title="0100000000000001"))
        self.assertIn('"o/r2"', (self.state / "swupd_key.h").read_text())

    def test_old_header_without_ready_flag(self):
        _, _, test_pk, _ = u.load_keys(self.c, self.state, "test")
        _, _, _, prod_pk = u.load_keys(self.c, self.state, "prod", True)
        old = self.header(test_pk, prod_pk).replace("static constexpr bool updateProdReady = true;\n", "")
        (self.state / "swupd_key.h").write_text(old)
        with self.assertRaisesRegex(ValueError, "Signing key changed"):
            u.write_header(self.state, self.header(test_pk, os.urandom(32)))
        u.write_header(self.state, self.header(test_pk, prod_pk))


if __name__ == "__main__":
    unittest.main()
