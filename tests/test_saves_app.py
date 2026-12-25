# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The settings app's saves: backing up and restoring on a made-up console, with a power cut, a
failure and a garbled write at every step (saves_app.cpp). Whatever happens the save is the old
one or the restored one. The PC app reads what it makes. Made-up saves, this computer only.
Every step takes many minutes, so only some are tried unless SAVES_APP_STRIDE=1 is set.
"""
import os
import re
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools/engine")]
import engine_saves  # noqa: E402

FAULTS = ("fopen fclose fflush fsync rename remove mkdir rmdir opendir readdir fread fwrite").split()
CHECKED = ["src/settings/saves.cpp", "src/settings/saves_restore.cpp", "src/save_editor/jksv_zip.cpp"]
OTHERS = ["src/save_editor/container.cpp", "tests/saves_app.cpp"]
PLAIN = ["src/settings/platform_desktop.c", "src/settings/platform_desktop_saves.c",
         "src/common/remove.c", "src/common/util.c"]
FLAGS = ["-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
         "-fno-sanitize-recover=undefined", "-I", ROOT / "include"]
COMMON, SYSTEM = "G00/CMNDAT.BIN", "S00/SYDAT.BIN"


def magic():
    text = (ROOT / "src/save_editor/container.hpp").read_text(encoding="utf-8")
    return int(re.search(r"kSaveMagic = (0x[0-9A-Fa-f]+)", text)[1], 16)


def build(tmp):
    objects = []
    jobs = []
    for i, source in enumerate(CHECKED + OTHERS + PLAIN):
        objects.append(tmp / ("%d.o" % i))
        c = source.endswith(".c")
        jobs.append(subprocess.Popen(
            ["cc" if c else "c++", "-std=gnu11" if c else "-std=c++17", "-D_GNU_SOURCE",
             "-DSAVE_MAGIC=%du" % magic(), *FLAGS, "-c", ROOT / source, "-o", objects[-1]]))
        if len(jobs) % 3 == 0:
            jobs[-3].wait()
    if any(job.wait() for job in jobs):
        raise AssertionError("does not build")
    names = [("--redefine-sym", "%s=fault_%s" % (name, name)) for name in FAULTS]
    names += [("--redefine-sym", "o2n_ui_save_commit=fault_commit"),
              ("--redefine-sym", "o2n_ui_save_open=fault_open")]
    for made in objects[:len(CHECKED)]:
        subprocess.run(["objcopy", *(word for pair in names for word in pair), made], check=True)
    subprocess.run(["c++", "-fsanitize=address,undefined", *objects, "-lz", "-o", tmp / "saves"],
                   check=True)
    return tmp / "saves"


def refused_zips(folder):
    """Zips that are whole, but no save to restore."""
    folder.mkdir()
    head = magic().to_bytes(4, "little") + bytes(400)
    for name, files in {
            "photo.zip": {"photo.jpg": b"x"},
            "no-system.zip": {COMMON: head},
            "not-the-games.zip": {COMMON: b"y" * 500, SYSTEM: b"x"},
            "short.zip": {COMMON: head[:9], SYSTEM: b"x"},
            "up.zip": {COMMON: head, SYSTEM: b"x", "../evil": b"x"},
            "absolute.zip": {COMMON: head, SYSTEM: b"x", "/evil": b"x"},
            "device.zip": {COMMON: head, SYSTEM: b"x", "sdmc:/evil": b"x"},
            "two-saves.zip": {"a/" + COMMON: head, "a/" + SYSTEM: b"x", "b/" + COMMON: head},
            "more.zip": {"a/" + COMMON: head, "a/" + SYSTEM: b"x", "other.bin": b"x"}}.items():
        with zipfile.ZipFile(folder / name, "w") as z:
            for entry, data in files.items():
                z.writestr(entry, data)


class SavesAppTest(unittest.TestCase):
    def test_native(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            exe = build(tmp)
            work = tmp / "work"
            work.mkdir()
            refused_zips(work / "zips")
            began = time.time()
            done = subprocess.run([exe, work], capture_output=True, text=True,
                                  env={"SAVES_APP_STRIDE": "11", **os.environ})
            self.assertIn("SAVES_APP_PASS", done.stdout,
                          "ended with %d\n" % done.returncode + done.stdout + done.stderr[-3000:])
            print(done.stdout, "%.0f s" % (time.time() - began))
            self.the_pc_app_reads_them(work / "card/switch/pkp2nx/saves", began)

    def test_the_console_is_asked_for_no_other_save(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test"
            subprocess.run(["cc", "-std=gnu11", *FLAGS, "-I", ROOT / "tests/platform_mock",
                            ROOT / "src/settings/platform_switch_saves.c",
                            ROOT / "tests/test_platform_switch_saves.c", "-o", exe], check=True)
            done = subprocess.run([exe], capture_output=True, text=True)
            self.assertIn("PLATFORM_SWITCH_SAVES_PASS", done.stdout, done.stderr)

    def the_pc_app_reads_them(self, folder, began):
        names = sorted(p.name for p in folder.iterdir())
        self.assertEqual(len(names), 2, names)
        for name in names:
            self.assertTrue(engine_saves.usable(name))
            engine_saves.check_backup(folder / name)
        self.assertEqual(engine_saves.made_at(names[0]),
                         time.mktime((2026, 12, 20, 10, 0, 0, 0, 0, -1)))
        self.assertLess(abs(engine_saves.made_at(names[1]) - time.time()), time.time() - began + 5)


if __name__ == "__main__":
    unittest.main()
