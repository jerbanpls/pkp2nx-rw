# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""usage: check-build-id.py <pkp2nx-game.elf> <pkp2nx-game.nso>

Checks that a runtime can name its own build in the log. It does so
(src/runtime/boot_log.c) by looking for the linker's build ID note in the
0x1000 bytes below __relro_start, a word at a time. So the note has to be
there, and its ID has to begin like the module ID in the NSO's header, which
scripts/runtime-build-id.sh writes down and a tester's log is looked up by.
"""
import os
import subprocess
import sys

SECTION = ".note.gnu.build-id"
SEARCHED = 0x1000
# Name of 4 bytes, ID of 20, type 3 (NT_GNU_BUILD_ID), the name; then the ID.
HEAD = b"\4\0\0\0\x14\0\0\0\3\0\0\0GNU\0"
NOTE = len(HEAD) + 20
MODULE_ID = 0x40  # in the NSO's header
SHOWN = 8         # bytes of the ID in the log


def fail(why):
    sys.exit("check-build-id: " + why)


def binutil(name, *args):
    """The output lines of one of devkitA64's tools, split into words."""
    home = os.environ.get("DEVKITPRO") or "/opt/devkitpro"
    program = os.path.join(home, "devkitA64", "bin", "aarch64-none-elf-" + name)
    text = subprocess.run([program, *args], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          text=True, check=True).stdout
    return [line.replace("]", "] ").split() for line in text.splitlines()]


def relro_start(elf):
    found = [int(row[0], 16) for row in binutil("nm", elf)
             if len(row) == 3 and row[2] == "__relro_start"]
    return found[-1] if found else fail("no __relro_start in %s" % elf)


def note_place(elf):
    """(address, offset in the file) of the build ID note."""
    for row in binutil("readelf", "-S", "-W", elf):
        if SECTION in row:  # name, type, address, offset, size ...
            _name, _type, address, offset = row[row.index(SECTION):][:4]
            return int(address, 16), int(offset, 16)
    return fail("no %s section in %s" % (SECTION, elf))


def read_at(path, offset, size):
    with open(path, "rb") as f:
        f.seek(offset)
        return f.read(size)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__.splitlines()[0])
    elf, nso = sys.argv[1:]
    end = relro_start(elf)
    address, offset = note_place(elf)
    below = end - NOTE - address
    if address % 4 or not 0 <= below <= SEARCHED:
        fail("the build ID note at 0x%x is not within the 0x1000 bytes below __relro_start (0x%x)"
             % (address, end))
    note = read_at(elf, offset, NOTE)
    if not note.startswith(HEAD):
        fail("%s has a note that is not a GNU build ID of 20 bytes" % elf)
    logged = note[len(HEAD):][:SHOWN]
    module = read_at(nso, MODULE_ID, SHOWN)
    if logged != module:
        fail("the note's ID %s is not the NSO's module ID %s" % (logged.hex(), module.hex()))
    print("check-build-id: runtime build %s found where the log reads it" % logged.hex())


if __name__ == "__main__":
    main()
