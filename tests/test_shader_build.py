# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The shader build (tools/shaders/o2n_shbuild.py) with stand-ins for the
translator and uam, and the fold table (o2n_gsfold.py). No game data."""
import gzip
import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHADERS = os.path.join(ROOT, "tools", "shaders")
sys.path.insert(0, SHADERS)
import o2n_gsfold  # noqa: E402
import o2n_gsfold_read  # noqa: E402
from o2n_shb_store import GLSL, MODULE, NOTE, RESULT, Store, unpack  # noqa: E402

XLATE = """#!/usr/bin/env python3
import json, os, sys
made = open(sys.argv[3], "w")
for job in json.load(open(sys.argv[2])):
    key = job["key"]
    if key.startswith("f"):
        print("FAIL\\t%s\\t%s\\tboom\\there" % (key, job["stage"]), file=sys.stderr)
        continue
    path, offset, size = job["code"]
    code = open(path, "rb").read()[offset:offset + size]
    glsl = "// %s %s %s\\n" % (job["stage"], code[0], job["c1"][1:])
    note = json.dumps({"stage": job["stage"]})
    made.write("%s %d %d\\n%s%s" % (key, len(glsl), len(note), glsl, note))
"""
# As uam before --serve; the build then starts one for each shader.
UAM = """#!/usr/bin/env python3
import os, sys
if len(sys.argv) == 2:
    sys.exit(1)
open(sys.argv[-2], "wb").write(open(sys.argv[-1], "rb").read())
open(os.path.join(os.path.dirname(sys.argv[0]), "ran"), "a").write("x")
"""


# One that stays open. It fails with a "gs", dies at a "ps" that is not its first
# and is slow to end.
OPEN_UAM = """#!/usr/bin/env python3
import os, sys
ran = os.path.join(os.path.dirname(sys.argv[0]), "ran")
if sys.argv[1:] == ["--o2n-id"]:
    sys.exit(1)
if sys.argv[1:] != ["--serve"]:
    open(ran, "a").write("x")
    data = open(sys.argv[-1], "rb").read()
    if b" gs" in data:
        sys.exit("no good")
    open(sys.argv[-2], "wb").write(data)
    sys.exit(0)
open(ran, "a").write("s")
count = 0
for line in iter(sys.stdin.buffer.readline, b""):
    stage, size = line.split()
    data = sys.stdin.buffer.read(int(size))
    if stage == b"frag" and count:
        os._exit(3)
    count += 1
    sys.stderr.write("warning: from the open one\\n\4\\n")
    sys.stderr.flush()
    bad = stage == b"geom"
    sys.stdout.buffer.write(b"%d %d\\n" % (bad, 0 if bad else len(data)) + (b"" if bad else data))
    sys.stdout.buffer.flush()
"""


KILLED_ONCE = """
import os
if len(__import__("sys").argv) != 2:
    try:
        os.close(os.open(__file__ + ".once", os.O_CREAT | os.O_EXCL))
    except FileExistsError:
        pass
    else:
        os.kill(os.getpid(), 9)
"""
QUICK_BUILD = """import sys
sys.path[:0] = [%r, %r]
import o2n_guard
o2n_guard.TRY_AGAIN = 0.1
import o2n_shbuild
sys.exit(o2n_shbuild.main())
"""


def script(path, text):
    with open(path, "w") as out:
        out.write(text)
    os.chmod(path, 0o755)


@unittest.skipIf(os.name == "nt", "the stand-ins are scripts")
class Build(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        d = self.tmp.name
        self.work, self.extract = os.path.join(d, "work"), os.path.join(d, "ex")
        os.makedirs(os.path.join(self.extract, "parts"))
        os.makedirs(os.path.join(d, "bin"))
        script(os.path.join(d, "bin", "o2n_xlate"), XLATE)
        for name in ("o2n_xlate.dll", "libcoreclr.so"):
            open(os.path.join(d, "bin", name), "w").close()
        script(os.path.join(d, "uam"), UAM)
        # setarch may be refused inside a container.
        script(os.path.join(d, "bin", "setarch"), "#!/bin/sh\nshift\nexec \"$@\"\n")
        control = bytearray(0x100)
        struct.pack_into("<I", control, 0x38, 32)
        struct.pack_into("<II", control, 0x40, 32, 64)
        rows = ["key\tstage\tpart\toffset\tcontrol\tcode\tsource"]
        blob = bytes(256)  # so that offsets matter
        for key, stage in (("a" * 16, "vs"), ("b" * 16, "ps"), ("f" * 16, "cs")):
            rows.append("%s\t%s\t0.bin\t%d\t256\t64\tx" % (key, stage, len(blob)))
            blob += bytes(control) + key[:1].encode() + bytes(63)
        with open(os.path.join(self.extract, "shaders.tsv"), "w") as out:
            out.write("\n".join(rows) + "\n")
        with open(os.path.join(self.extract, "parts", "0.bin"), "wb") as out:
            out.write(blob)

    def build(self, program=os.path.join(SHADERS, "o2n_shbuild.py"), options=(), xlate="o2n_xlate.dll"):
        d = self.tmp.name
        env = dict(os.environ, PATH=os.path.join(d, "bin") + os.pathsep + os.environ["PATH"])
        return subprocess.run(
            [sys.executable, "-I", program, "--no-profile",
             "-j", "2", *options, "--uam", os.path.join(d, "uam"), "--xlate",
             os.path.join(d, "bin", xlate), self.extract, self.work],
            capture_output=True, text=True, env=env)

    def load(self, *path):
        with open(os.path.join(self.work, *path)) as stream:
            return stream.read()

    def test_build_and_rerun(self):
        done = self.build()
        self.assertEqual(done.returncode, 1, done.stdout + done.stderr)
        self.assertIn("o2n_shbuild: 3 shaders, 3 to translate", done.stdout)
        self.assertIn("all: 3, ok 2, failed 1 (failed.txt)", done.stdout)
        self.assertIn("translate_failed\tboom @ here", self.load("failed.txt"))
        jobs = json.loads(self.load("jobs.json"))
        self.assertEqual(list(jobs[0])[:4], ["key", "stage", "code", "c1"])
        self.assertFalse(os.path.exists(os.path.join(self.work, "xlate_done.txt")))
        self.assertFalse(os.path.exists(os.path.join(self.work, "in")))
        kept = self.kept()
        self.assertEqual(sorted(kept), ["a" * 16, "b" * 16])
        self.assertEqual(self.compiles(), 2)
        again = self.build()
        self.assertIn("o2n_shbuild: 3 shaders, 0 to translate", again.stdout)
        self.assertEqual((self.kept(), self.compiles()), (kept, 2))
        self.assertEqual(sorted(os.listdir(self.work)), [
            "failed.txt", "jobs.json", "results.tsv", "store", "summary.txt", "tools.json",
            "xlate_fails.tsv"])

    def test_translator_reads_from_the_parts(self):
        self.build()
        with Store(self.work) as store:
            made = [gzip.decompress(store.get(key * 16, GLSL)) for key in "ab"]
        self.assertEqual(made, [b"// vs 97 [544, 32]\n", b"// ps 98 [864, 32]\n"])

    def test_uam_that_stays_open(self):
        """Results are those of a uam a shader; one that fails or crashes in an
        open uam gets one of its own, and only that one's word counts."""
        with open(os.path.join(self.extract, "shaders.tsv"), "a") as out:
            for key, stage in (("c" * 16, "ps"), ("d" * 16, "gs"), ("e" * 16, "ds")):
                out.write("%s\t%s\t0.bin\t256\t256\t64\tx\n" % (key, stage))
        self.build()
        wanted = self.kept()
        self.work += "-open"
        os.unlink(os.path.join(self.tmp.name, "ran"))
        script(os.path.join(self.tmp.name, "uam"), OPEN_UAM)
        done = self.build()
        self.assertIn("translate_failed\tboom @ here", self.load("failed.txt"), done.stderr)
        made = self.kept()
        self.assertEqual(sorted(made), sorted(wanted))
        for key, (glsl, note, module, result) in made.items():
            result = json.loads(result)
            if key.startswith("d"):
                self.assertEqual((result["rc"], result["err"], module), (1, "no good", None))
            else:
                self.assertEqual([glsl, note, module], wanted[key][:3])
                self.assertEqual((result["rc"], result["note"]), (0, ""))
        with open(os.path.join(self.tmp.name, "ran")) as stream:
            ran = stream.read()
        self.assertLess(ran.count("x"), 4, ran)
        self.assertGreater(ran.count("s"), 0, ran)

    def test_a_folder_of_an_earlier_version(self):
        self.build()
        kept = self.kept()
        self.assertEqual(unpack(self.work), 8)
        self.assertFalse(os.path.exists(os.path.join(self.work, "store")))
        self.assertTrue(self.load("comp", "a" * 16 + ".json"))
        done = self.build()
        self.assertIn("o2n_shbuild: carried over 2 of 2", done.stdout)
        self.assertIn("0 to translate", done.stdout)
        self.assertEqual((self.kept(), self.compiles()), (kept, 2))
        self.assertFalse(os.path.exists(os.path.join(self.work, "comp")))

    def test_killed_for_memory_is_no_failure(self):
        """A translator and a compile that the system ends for want of memory
        run again; the result is that of a build left alone."""
        self.build()
        wanted, results = self.kept(), self.load("results.tsv")
        self.work += "-again"
        d = self.tmp.name
        for name, text in ((os.path.join("bin", "o2n_xlate"), XLATE), ("uam", UAM)):
            script(os.path.join(d, name), text.replace("\n", KILLED_ONCE, 1))
        # The wait before the next try, shortened.
        site = os.path.join(d, "quick.py")
        script(site, QUICK_BUILD % (os.path.join(ROOT, "tools", "host"), SHADERS))
        done = self.build(site)
        self.assertEqual(done.returncode, 1, done.stdout + done.stderr)
        self.assertIn("memory ran short (2 times so far)", done.stdout, done.stderr)
        self.assertEqual(self.load("results.tsv"), results)
        again = self.kept()
        self.assertEqual(sorted(again), sorted(wanted))
        for key, (glsl, note, module, result) in again.items():
            self.assertEqual([glsl, note, module], wanted[key][:3])
            self.assertEqual((json.loads(result)["rc"], json.loads(result)["note"]), (0, ""))

    def test_a_translator_that_dies_costs_one_shader(self):
        with open(os.path.join(self.extract, "shaders.tsv"), "a") as out:
            for number in range(9):
                out.write("%s\tps\t0.bin\t256\t256\t64\tx\n" % (("%d" % number) * 16))
        # What it had made before that is in its file; the rest of its share is not.
        script(os.path.join(self.tmp.name, "bin", "o2n_xlate"),
               XLATE.replace('    path, off', '    made.flush()\n    if key.startswith("3"):\n'
                             '        os.abort()\n    path, off'))
        done = self.build()
        self.assertEqual(done.returncode, 1, done.stdout + done.stderr)
        self.assertIn("all: 12, ok 10, failed 2 (failed.txt)", done.stdout)
        self.assertIn("3" * 16 + "\tps\ttranslate_failed\tthe translator stopped", self.load("failed.txt"))
        # One that is broken altogether is no matter of the shaders.
        self.work += "-broken"
        script(os.path.join(self.tmp.name, "bin", "o2n_xlate"),
               "#!/usr/bin/env python3\nimport sys\nsys.exit('no such framework')\n")
        done = self.build()
        self.assertIn("the translator failed: no such framework", done.stderr)
        self.assertFalse(os.path.exists(os.path.join(self.work, "xlate_fails.tsv")))

    def test_a_failure_of_the_moment_is_tried_again(self):
        """Out of time, or a module cut short by a full drive; a shader that
        does not compile stays failed."""
        d = self.tmp.name
        failing = UAM + """
import time
data = open(sys.argv[-1], "rb").read()
busy = os.path.exists(os.path.join(os.path.dirname(sys.argv[0]), "busy"))
if b"// vs" in data and busy:
    time.sleep(30)
elif b"// ps" in data and busy:
    open(sys.argv[-2], "wb").write(b"DKSH" + bytes([24, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0]))
elif b"// gs" in data:
    sys.exit("no good")
"""
        with open(os.path.join(self.extract, "shaders.tsv"), "a") as out:
            out.write("%s\tgs\t0.bin\t256\t256\t64\tx\n" % ("c" * 16))
        script(os.path.join(d, "uam"), failing)
        open(os.path.join(d, "busy"), "w").close()
        done = self.build(options=["--timeout", "1"])
        self.assertIn("all: 4, ok 0, failed 4", done.stdout, done.stderr)
        self.assertIn("could not be written whole", self.load("failed.txt"))
        before = self.compiles()
        os.unlink(os.path.join(d, "busy"))
        done = self.build()
        self.assertIn("all: 4, ok 2, failed 2", done.stdout, done.stderr)
        self.assertEqual(self.compiles() - before, 2)

    def kept(self):
        with Store(self.work) as store:
            return {key: [store.get(key, kind) for kind in (GLSL, NOTE, MODULE, RESULT)]
                    for key in store.keys(NOTE)}

    def compiles(self):
        with open(os.path.join(self.tmp.name, "ran")) as stream:
            return len(stream.read())

    def test_translator_without_dotnet(self):
        for name in ("o2n_xlate.dll", "libcoreclr.so"):
            os.unlink(os.path.join(self.tmp.name, "bin", name))
        done = self.build(xlate="o2n_xlate")
        self.assertIn("all: 3, ok 2, failed 1 (failed.txt)", done.stdout, done.stderr)
        self.assertIn("0 to translate", self.build(xlate="o2n_xlate").stdout)
        # Another program is another translator, though no .dll changed.
        with open(os.path.join(self.tmp.name, "bin", "o2n_xlate"), "a") as out:
            out.write("# newer\n")
        self.assertIn("built with another translator", self.build(xlate="o2n_xlate").stdout)


class Fold(unittest.TestCase):
    GLSL = ("layout (invocations = 1, triangles) in;\n"
            "layout (triangle_strip, max_vertices = 3) out;\nvoid main()\n{\n"
            "    gl_Layer = floatBitsToInt(gp_c3.data[1].y) + 1;\n" +
            "".join("".join("    gl_Position.%s = gl_in[%d].gl_Position.%s;\n" % (c, v, c)
                            for c in "xyzw") + "    EmitVertex();\n" for v in range(3)) +
            "    EndPrimitive();\n}\n")

    def test_recipe_and_table(self):
        folded = o2n_gsfold.recipe(self.GLSL)
        self.assertIsNone(folded[1])
        self.assertEqual(o2n_gsfold.describe(folded),
                         "no mask (viewport 0), layer (c3[0x14] + 0x1)")
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "t")
            o2n_gsfold.write_table(path, {7: o2n_gsfold.entry(7, folded)})
            with open(path, "rb") as stream:
                data = stream.read()
            self.assertEqual(data[:16], b"O2NGSFD1" + struct.pack("<II", 1, 0))
            self.assertEqual(data[16:27], struct.pack("<QBBB", 7, 2, 0, 13))
            self.assertEqual(len(data), 144)
            self.assertEqual(o2n_gsfold.update_table(path, []), 1)

    def test_no_recipe(self):
        with self.assertRaisesRegex(o2n_gsfold_read.NoRecipe, "a division"):
            o2n_gsfold.recipe(self.GLSL.replace("+ 1;", "/ 2;"))


if __name__ == "__main__":
    unittest.main()
