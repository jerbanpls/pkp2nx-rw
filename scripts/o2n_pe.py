# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Which DLLs do the Windows files in a package ask for, and will a player have them?

    imports(file)            the DLL names one .exe, .dll or .pyd asks for
    validate(files, dirs)    fails unless each is in the package or part of Windows
    tree_files(folder)       the files to give to validate

The files are only read, never loaded: that a program starts on the computer it
was built on says nothing, the DLLs may just be lying around there. The format is
Microsoft's "PE Format" document."""

import re
import struct
from pathlib import Path, PurePosixPath

KINDS = {".exe", ".dll", ".pyd"}

# What Windows itself brings, by what we need it for. A name that is missing here
# stops the build; look up that it is on every Windows 10 before adding it.
WINDOWS = {name for names in (
    "kernel32 kernelbase ntdll advapi32 cfgmgr32 powrprof psapi userenv version wtsapi32",
    "msvcrt ucrtbase",                                                  # C runtimes
    "user32 gdi32 comctl32 comdlg32 dwmapi imm32 msimg32 oleacc shcore shell32 shlwapi "
    "usp10 uxtheme",                                                    # windows and text
    "d2d1 dwrite dxgi avicap32 avrt mf mfplat mfuuid winmm",            # picture and sound
    "ole32 oleaut32 propsys rpcrt4 msi cabinet mscoree",                # components, .NET
    "bcrypt bcryptprimitives crypt32 cryptbase cryptui msasn1 ncrypt secur32 sspicli "
    "wintrust",                                                         # keys, signatures
    "dnsapi iphlpapi netapi32 normaliz winhttp wlanapi ws2_32",         # network
    "hid setupapi winscard winspool dbghelp",                           # devices, crash dumps
) for name in names.split()}
# The names that stand for a group of Windows functions, not for a file.
API_SET = re.compile(r"(api|ext)-ms-win-[a-z0-9-]+-l\d+-\d+-\d+\.dll")
DLL_NAME = re.compile(r"[\w.+-]+\.dll", re.ASCII)


class Image:
    """A PE file's bytes, read by the address its parts have once it is loaded."""

    def __init__(self, data):
        self.data = data
        header = self.number("I", 0x3c)
        if not (data.startswith(b"MZ") and data.startswith(b"PE\0\0", header)):
            raise ValueError("not a PE image")
        sections, size = self.number("H", header + 6), self.number("H", header + 20)
        optional = header + 24
        # 32-bit and 64-bit files: where the file wants to be, and the table of tables.
        kind = self.number("H", optional)
        if kind not in (0x10b, 0x20b):
            raise ValueError("unknown PE optional header")
        wide = kind == 0x20b
        self.base = self.number("Q", optional + 24) if wide else self.number("I", optional + 28)
        tables = 112 if wide else 96
        count = self.number("I", optional + tables - 4)
        if tables + 8 * count > size:
            raise ValueError("truncated PE directories")
        self.tables = [self.numbers("II", optional + tables + 8 * i) for i in range(count)]
        # Per section: address, bytes in the file, place in the file.
        self.sections = [self.numbers("III", optional + size + 40 * i + 12)
                         for i in range(sections)]

    def numbers(self, kinds, at):
        try:
            return struct.unpack_from("<" + kinds, self.data, at)
        except struct.error:
            raise ValueError("truncated PE headers") from None

    def number(self, kind, at):
        return self.numbers(kind, at)[0]

    def rest_of_section(self, address):
        """The file's bytes from `address` to the end of the section it is in."""
        for start, size, place in self.sections:
            if start <= address < start + size and place + size <= len(self.data):
                return self.data[place + address - start:place + size]
        raise ValueError("import data outside PE sections")

    def entries(self, table, words):
        """The entries, `words` numbers each, of a table that ends with one of zeros."""
        address, size = self.tables[table] if table < len(self.tables) else (0, 0)
        if not (address or size):
            return
        block = self.rest_of_section(address)
        if size > len(block):
            raise ValueError("import data outside PE sections")
        whole = size - size % (4 * words)
        for entry in struct.iter_unpack("<%dI" % words, block[:whole]):
            if not any(entry):
                return
            yield entry
        raise ValueError("unterminated PE import table")

    def dll_name(self, address):
        name, end, _ = self.rest_of_section(address).partition(b"\0")
        text = name.decode("ascii", "replace").lower()
        if not (end and DLL_NAME.fullmatch(text)):
            raise ValueError("invalid DLL import name")
        return text

    def imports(self):
        # Table 1: loaded at the start. Table 13: at the first call; in old files
        # its addresses count from 0 instead of from the start of the image.
        for entry in self.entries(1, 5):
            yield self.dll_name(entry[3])
        for flags, name, *_ in self.entries(13, 8):
            yield self.dll_name(name if flags & 1 else name - self.base)


def imports(path):
    """`path`: a file's name, or anything with read_bytes (a zipfile.Path)."""
    if isinstance(path, str):
        path = Path(path)
    return set(Image(path.read_bytes()).imports())


def is_windows(dll):
    return dll.removesuffix(".dll") in WINDOWS or API_SET.fullmatch(dll) is not None


def validate(files, app_dirs=()):
    """`files`: pairs of a file's path in the package and the file. Windows looks for
    a DLL beside the file that asks, and beside the running program: `app_dirs` names
    the folders with a program that loads the .pyd and .dll files somewhere below it.
    Returns how many files were read; ValueError lists everything that is missing."""
    files = [(PurePosixPath(name), file) for name, file in files]
    files = [(name, file) for name, file in files if name.suffix.lower() in KINDS]
    # Windows does not tell capital letters apart.
    shipped = {str(name).lower() for name, _ in files}
    wrong = []
    for name, file in files:
        places = [name.parent] + [PurePosixPath(d) for d in app_dirs if name.is_relative_to(d)]
        try:
            for dll in sorted(imports(file)):
                if not (is_windows(dll) or any(str(p / dll).lower() in shipped for p in places)):
                    wrong.append("%s imports unbundled %s" % (name, dll))
        except (OSError, ValueError) as e:
            wrong.append("%s: %s" % (name, e))
    if wrong:
        raise ValueError("\n  ".join(wrong))
    return len(files)


def tree_files(root):
    found = (p for p in root.rglob("*") if p.suffix.lower() in KINDS and p.is_file())
    return [(p.relative_to(root).as_posix(), p) for p in sorted(found)]
