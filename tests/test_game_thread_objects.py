# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The objects that run on game threads: no FP or SIMD register, no C library call.

A game thread's FP registers belong to the game, and the C library's memset uses them.
The test needs a finished build. Give its folder in O2N_BUILD, else app/build is read."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import unittest

ROOT=Path(__file__).resolve().parents[1]
BUILD=Path(os.environ.get('O2N_BUILD',ROOT/'app/build'))
OBJDUMP=shutil.which('aarch64-none-elf-objdump') or '/opt/devkitpro/devkitA64/bin/aarch64-none-elf-objdump'
LIBC=re.compile(r'\b(mem(cpy|set|move|cmp|chr)|str[a-z]+|s?n?printf|malloc|free)$')
# Known: ipc.o copies whole structs; the calls in romfs.o and gamelog.o are in the
# functions that boot calls before the game runs.
KNOWN={'ipc.o':{'memcpy','memset'},'romfs.o':{'free','malloc','memset'},'gamelog.o':{'memcpy'}}


def names():
    text=(ROOT/'app/Makefile').read_text(encoding='utf-8').replace('\\\n',' ')
    return re.search(r'^GAME_THREAD_OBJS\s*:=(.*)$',text,re.M).group(1).split()


@unittest.skipUnless(Path(OBJDUMP).exists() and (BUILD/'gate.o').exists(),'finished console build required')
class GameThreadObjects(unittest.TestCase):
    def test_no_simd_register_and_no_libc(self):
        for name in names():
            with self.subTest(name):
                code=subprocess.run([OBJDUMP,'-dr','--no-show-raw-insn',str(BUILD/name)],
                                    check=True,capture_output=True,text=True).stdout
                # A branch names its target as a bare hex number, which can look like d8.
                used=[line for line in code.splitlines()
                      if re.match(r'\s+[0-9a-f]+:\s+(?!b\S*\s|bl\s|cbn?z\s|tbn?z\s|adrp?\s)\S+\s+[^<]*\b[vqds]\d+\b',line)]
                self.assertEqual(used[:3],[])
                calls={m for m in re.findall(r'R_AARCH64_(?:CALL|JUMP)26\s+(\S+)',code) if LIBC.match(m)}
                self.assertEqual(calls-KNOWN.get(name,set()),set())


if __name__=='__main__':unittest.main()
