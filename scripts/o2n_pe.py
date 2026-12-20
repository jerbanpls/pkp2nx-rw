"""Validate the native imports of a Windows package without loading its code."""

import re
import struct
from collections import defaultdict
from pathlib import Path, PurePosixPath


# Windows inbox libraries used by the desktop app, the host tools, and the
# bundled runtimes. Being installed on the build host is not enough.
SYSTEM_DLLS = frozenset("""
    advapi32 avicap32 avrt bcrypt bcryptprimitives cabinet cfgmgr32 comctl32 comdlg32 crypt32
    cryptbase cryptui d2d1 dbghelp dnsapi dwmapi dwrite dxgi gdi32 hid imm32 iphlpapi kernel32
    kernelbase mf mfplat mfuuid msasn1 mscoree msi msimg32 msvcrt ncrypt netapi32 normaliz
    ntdll ole32 oleacc oleaut32 powrprof propsys psapi rpcrt4 secur32 setupapi
    shcore shell32 shlwapi sspicli ucrtbase user32 userenv usp10 uxtheme version
    winhttp winmm winscard winspool wintrust wlanapi ws2_32 wtsapi32
""".split())
API_SET = re.compile(r"(?:api|ext)-ms-win-[a-z0-9-]+-l\d+-\d+-\d+\.dll")
PE_SUFFIXES = {".exe", ".dll", ".pyd"}


def imports(path):
    """Read the normal and delay-load import directories of a PE32 or PE32+ image."""
    data = Path(path).read_bytes() if isinstance(path, str) else path.read_bytes()
    try:
        pe, = struct.unpack_from("<I", data, 0x3c)
        if data[:2] != b"MZ" or data[pe:pe + 4] != b"PE\0\0":
            raise ValueError("not a PE image")
        section_count, = struct.unpack_from("<H", data, pe + 6)
        optional_size, = struct.unpack_from("<H", data, pe + 20)
        optional = pe + 24
        magic, = struct.unpack_from("<H", data, optional)
        if magic == 0x10b:
            image_base, = struct.unpack_from("<I", data, optional + 28)
            directories = 96
        elif magic == 0x20b:
            image_base, = struct.unpack_from("<Q", data, optional + 24)
            directories = 112
        else:
            raise ValueError("unknown PE optional header")
        count, = struct.unpack_from("<I", data, optional + directories - 4)
        if directories + count * 8 > optional_size:
            raise ValueError("truncated PE directories")
        sections = []
        for i in range(section_count):
            start, size, offset = struct.unpack_from(
                "<III", data, optional + optional_size + 40 * i + 12)
            sections.append((start, size, offset))

        def mapped(rva, length):
            for start, size, offset in sections:
                delta = rva - start
                if 0 <= delta and delta + length <= size and offset + size <= len(data):
                    return offset + delta, offset + size
            raise ValueError("import data outside PE sections")

        names = set()
        for index, stride, name_index in ((1, 20, 3), (13, 32, 1)):
            if index >= count:
                continue
            rva, size = struct.unpack_from("<II", data, optional + directories + index * 8)
            if rva == size == 0:
                continue
            base, _ = mapped(rva, size)
            for pos in range(base, base + size - stride + 1, stride):
                descriptor = struct.unpack_from("<" + "I" * (stride // 4), data, pos)
                if not any(descriptor):
                    break
                name_rva = descriptor[name_index]
                if index == 13 and not descriptor[0] & 1:
                    name_rva -= image_base
                offset, end = mapped(name_rva, 1)
                zero = data.index(b"\0", offset, end)
                name = data[offset:zero].decode("ascii").lower()
                if not re.fullmatch(r"[\w.+-]+\.dll", name, re.ASCII):
                    raise ValueError("invalid DLL import name")
                names.add(name)
            else:
                raise ValueError("unterminated PE import table")
        return names
    except struct.error as e:
        raise ValueError("truncated PE headers") from e


def validate(files, app_dirs=()):
    """Check (package path, disk path) pairs against their shipped DLLs.

    For extensions loaded by a bundled interpreter, app_dirs names the
    executable's directory, which Windows also searches for dependencies.
    """
    binaries = [(PurePosixPath(rel), src) for rel, src in files
                if PurePosixPath(rel).suffix.lower() in PE_SUFFIXES]
    dlls = defaultdict(set)
    for rel, _ in binaries:
        if rel.suffix.lower() == ".dll":
            dlls[str(rel.parent).lower()].add(rel.name.lower())
    app_dirs = tuple(PurePosixPath(d) for d in app_dirs)
    errors = []
    for rel, src in binaries:
        try:
            names = imports(src)
        except (OSError, ValueError) as e:
            errors.append(f"{rel}: {e}")
            continue
        available = set(dlls[str(rel.parent).lower()])
        for app_dir in app_dirs:
            if rel.is_relative_to(app_dir):
                available.update(dlls[str(app_dir).lower()])
        for name in sorted(names - available):
            if name[:-4] not in SYSTEM_DLLS and not API_SET.fullmatch(name):
                errors.append(f"{rel} imports unbundled {name}")
    if errors:
        raise ValueError("\n  ".join(errors))
    return len(binaries)


def tree_files(root):
    return [(p.relative_to(root).as_posix(), p) for p in sorted(root.rglob("*"))
            if p.is_file() and p.suffix.lower() in PE_SUFFIXES]
