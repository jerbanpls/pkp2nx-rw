# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The small form of a shader pack: what tools/host packs, the console's
src/common/smallpack.c unpacks to the same bytes, and damage is noticed."""
import contextlib
import io
from pathlib import Path
import json
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/host"))
import o2n_packfile as packfile  # noqa: E402
import o2n_shpack as shpack  # noqa: E402
import o2n_smallpack as small  # noqa: E402


def shader(rng, groups, tail=0, textures=0, stage=0):
    """A made-up shader: its lists, a module's control part, and code of `groups`
    groups of 32 bytes, much alike, with `tail` bytes behind them."""
    lists = struct.pack("<7Bx", stage, 1, textures, 0, 0, 0, 0) + bytes(2 + 2 * textures)
    lists += bytes(-len(lists) % 8)
    control = struct.pack("<6I", packfile.DKSH_MAGIC, 24, 64, 32 * groups + tail, 24, 1)
    control += struct.pack("<6I", 0, 0, 0, 0, 0, rng.randrange(64) * 16) + bytes(16)
    code = b"".join(struct.pack("<4Q", 0xFC0007E0 + rng.randrange(8), *(
        rng.randrange(1 << 16) | rng.choice((0x5C98, 0xEFD8, 0x4C68)) << 48 for _ in range(3)))
        for _ in range(groups))
    return lists + control + code + rng.randbytes(tail)


def quietly(run, *args, **named):
    with contextlib.redirect_stdout(io.StringIO()) as said:
        run(*args, **named)
    return said.getvalue()


@unittest.skipUnless(small.zstd, "this Python has no zstd")
class SmallPack(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.dir = Path(temp.name)
        self.pack = str(self.dir / "shaders.pack")
        rng = random.Random(7)
        self.shaders = [("%016x" % rng.getrandbits(64), shader(
            rng, n % 40, tail=n % 5 * 8, textures=n % 7, stage=n % 6)) for n in range(300)]
        # Every tenth is one that is there already, under another key.
        for n in range(0, 300, 10):
            self.shaders[n] = self.shaders[n][0], self.shaders[n + 1][1]
        self.shaders.sort(key=lambda item: int(item[0], 16))

    def write(self, form="small", limit=1 << 30):
        made = packfile.Plain if form == "plain" else \
            packfile.Small(packfile.Spool(str(self.dir)), self.pack)
        quietly(packfile.write_whole, self.pack, self.shaders, limit, made)
        return Path(self.pack).read_bytes()

    def built(self):
        """tests/smallpack.c, with the sanitizers where the compiler has them."""
        compiler = shutil.which("gcc") or shutil.which("clang")
        if not compiler:
            self.skipTest("no C compiler")
        program = str(self.dir / "smallpack")
        for checks in (["-fsanitize=address,undefined", "-fno-sanitize-recover=all"], []):
            done = subprocess.run(
                [compiler, "-std=gnu11", "-g", "-O1", "-Wall", "-Wextra", "-Werror", *checks,
                 "-I", str(ROOT / "include"), str(ROOT / "tests/smallpack.c"),
                 str(ROOT / "src/common/smallpack.c"), "-lzstd", "-o", program],
                capture_output=True, text=True)
            if "asan" not in done.stderr and "ubsan" not in done.stderr:
                break
        if "zstd" in done.stderr and done.returncode:
            self.skipTest("no zstd library for C")
        self.assertEqual(done.returncode, 0, done.stderr)
        return program

    def test_order_and_back(self):
        for _key, one in self.shaders:
            self.assertEqual(small.gpu_order(small.packed_order(one)), one)

    def test_same_shaders_and_far_smaller(self):
        plain = len(self.write("plain"))
        self.assertLess(3 * len(self.write()), plain)
        self.assertTrue(packfile.is_small(self.pack))
        self.assertEqual(sorted(packfile.all_shaders(self.pack).items()), sorted(self.shaders))
        with packfile.PackReader(self.pack) as part:
            self.assertEqual(len({at for _key, at, _size in part.places}),
                             len({one for _key, one in self.shaders}))

    def test_a_second_run_keeps_the_file(self):
        first = self.write()
        when = Path(self.pack).stat().st_mtime_ns
        self.assertEqual(self.write(), first)
        self.assertEqual(Path(self.pack).stat().st_mtime_ns, when)
        # One more shader: the shared words stay, and so does what was packed.
        self.shaders.append(("f" * 16, shader(random.Random(9), 30)))
        self.write()
        with packfile.PackReader(self.pack) as part:
            self.assertIn(part.coder.shared, first)
        self.assertEqual(packfile.all_shaders(self.pack), dict(self.shaders))

    def test_parts(self):
        whole = len(self.write())
        self.write(limit=whole // 2)
        self.assertGreater(len(list(packfile.pack_files(self.pack))), 1)
        self.assertEqual(packfile.all_shaders(self.pack), dict(self.shaders))

    def test_convert_there_and_back(self):
        plain = self.write("plain")
        kept = self.dir / shpack.FIX_NAME, self.dir / shpack.RECORD_NAME
        for path in kept:
            path.write_bytes(b"stays")
        said = quietly(shpack.main, ["--make-small", self.pack])
        self.assertIn("300 shaders", said)
        self.assertTrue(packfile.is_small(self.pack))
        self.assertEqual(packfile.all_shaders(self.pack), dict(self.shaders))
        self.assertIn("nothing to do", quietly(shpack.main, ["--make-small", self.pack]))
        quietly(shpack.main, ["--make-plain", self.pack])
        self.assertEqual(Path(self.pack).read_bytes(), plain)
        self.assertEqual([path.read_bytes() for path in kept], [b"stays"] * 2)

    def test_constants_are_counted_in_both_forms(self):
        self.write("plain")
        count = shpack.old_dfdy_count(self.pack)
        self.write()
        self.assertEqual(shpack.old_dfdy_count(self.pack), count)

    def engine(self, *words):
        """The engine's last answer in a repository with one made-up game."""
        repo = self.dir / "repo"
        game = repo / "games/made-up"
        if not repo.exists():
            game.mkdir(parents=True)
            for part in ("tools", "include", "scripts"):
                (repo / part).symlink_to(ROOT / part)
            (game / "profile.ini").write_text("name = Made Up\nfolder = made-up\nversion = 0\n"
                                              "title_id = 0x0100000000001000\n")
            (game / "local.ini").write_text("shader_pack = %s\n" % self.pack)
        env = {k: v for k, v in os.environ.items() if not k.startswith("O2N_")}
        env.update(HOME=str(self.dir), O2N_WORK=str(self.dir / "work"),
                   O2N_SHADER_PYTHON=sys.executable)
        ran = subprocess.run([sys.executable, "-I", str(ROOT / "tools/engine/o2n_engine.py"), "--repo",
                              str(repo), *words], env=env, capture_output=True, encoding="utf-8",
                             timeout=60)
        lines = [json.loads(line) for line in ran.stdout.splitlines()]
        if any(line.get("code") == "no_python" or "lacks its packages" in line.get("text", "") for line in lines):
            self.skipTest("this Python lacks the shader tools' packages")
        self.assertTrue(lines[-1].get("ok"), lines)
        return next(line for line in lines if line["t"] == "result")["data"]

    def shrinks(self):
        """Whether the app offers it, on the step of the shaders."""
        return next(step["can_shrink"] for step in self.engine("state", "made-up")["steps"]
                    if step["id"] == "shaders")

    def test_the_app_makes_a_pack_smaller(self):
        self.write("plain", limit=100000)
        before = sum(os.path.getsize(path) for path in packfile.pack_files(self.pack))
        self.assertTrue(self.shrinks())
        said = self.engine("shrink-pack", "made-up")
        self.assertEqual((said.get("before"), said.get("after")),
                         (before, os.path.getsize(self.pack)), said)
        self.assertLess(said["after"], before // 2)
        self.assertFalse((self.dir / "shaders.1.pack").exists())
        self.assertFalse(self.shrinks())

    def test_a_copy_makes_the_pack_small_first(self):
        self.write("plain")
        card = self.dir / "card"
        (card / "switch/pkp2nx").mkdir(parents=True)
        self.engine("state", "made-up")
        self.engine("--via", str(card), "push", "made-up", "pack")
        sent = card / "switch/pkp2nx/games/made-up/shaders.pack"
        self.assertTrue(packfile.is_small(self.pack))
        self.assertEqual(sent.read_bytes(), Path(self.pack).read_bytes())

    def test_a_copy_goes_on_when_that_fails(self):
        plain = self.write("plain")
        card = self.dir / "card"
        (card / "switch/pkp2nx").mkdir(parents=True)
        self.engine("state", "made-up")
        (self.dir / "work/made-up").mkdir(parents=True, exist_ok=True)
        sys.path.insert(0, str(ROOT / "tools/engine"))
        import engine_work as work
        lock = work.JobLock(str(self.dir / "work/made-up"), work.PACK_LOCK)
        self.assertTrue(lock.acquire())
        self.addCleanup(lock.release)
        self.engine("--via", str(card), "push", "made-up", "pack")
        self.assertEqual((card / "switch/pkp2nx/games/made-up/shaders.pack").read_bytes(), plain)

    def test_what_a_cut_conversion_left_is_removed(self):
        self.write("plain", limit=100000)
        plain = {path: Path(path).read_bytes() for path in packfile.pack_files(self.pack)}
        self.assertGreater(len(plain), 2)
        self.write()
        for path, data in list(plain.items())[1:]:
            Path(path).write_bytes(data)
        self.assertTrue(self.shrinks())
        quietly(shpack.main, ["--make-small", self.pack])
        self.assertEqual(list(packfile.pack_files(self.pack)), [self.pack])
        self.assertEqual(packfile.all_shaders(self.pack), dict(self.shaders))
        self.assertFalse(self.shrinks())

    def test_a_pack_that_was_cut_short_is_replaced(self):
        whole = self.write()
        for end in (20, 24 + 16 * 10, len(whole) // 2, len(whole) - 1):
            Path(self.pack).write_bytes(whole[:end])
            self.write()
            self.assertEqual(packfile.all_shaders(self.pack), dict(self.shaders), end)

    def test_making_it_smaller_is_no_build(self):
        self.write("plain")
        self.engine("state", "made-up")
        sys.path.insert(0, str(ROOT / "tools/engine"))
        import engine_work as work
        home = next((self.dir / "work").glob("**/"), self.dir / "work") / "made-up"
        home.mkdir(parents=True, exist_ok=True)
        lock = work.JobLock(str(home), work.PACK_LOCK)
        self.assertTrue(lock.acquire())
        self.addCleanup(lock.release)
        self.assertNotEqual((self.engine("state", "made-up")["job"] or {}).get("state"), "running")
        with self.assertRaisesRegex(AssertionError, "being made smaller"):
            self.engine("shrink-pack", "made-up")
        self.assertFalse(packfile.is_small(self.pack))

    def test_damage(self):
        whole = bytearray(self.write())
        with packfile.PackReader(self.pack) as part:
            _key, at, size = part.places[5]
        whole[at + size // 2] ^= 0x10
        Path(self.pack).write_bytes(whole)
        with self.assertRaises(packfile.BadPack):
            packfile.all_shaders(self.pack)

    def test_the_console_unpacks_the_same(self):
        self.write()
        program = self.built()
        out = subprocess.run([program, self.pack], capture_output=True, check=True).stdout
        found, at = {}, 0
        while at < len(out):
            key, size = struct.unpack_from("<QI", out, at)
            found["%016x" % key] = out[at + 12:at + 12 + size]
            at += 12 + size
        self.assertEqual(found, dict(self.shaders))

    def test_the_console_notices_damage(self):
        self.write()
        done = subprocess.run([self.built(), self.pack, "damage"], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        through, tries = map(int, done.stdout.split(" of "))
        # A changed bit of the frame's head that means nothing may pass, with the right bytes.
        self.assertLess(through * 100, tries, done.stdout)


if __name__ == "__main__":
    unittest.main()
