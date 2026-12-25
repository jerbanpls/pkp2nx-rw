# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The shader extractor on a made-up dump: every container it reads, built
here byte for byte, and a run over all of them. Nothing comes from a game."""
import hashlib
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHADERS = ROOT / "tools" / "shaders"
sys.path.insert(0, str(SHADERS))
import o2n_cra  # noqa: E402
from shaderfind import files, nvn2  # noqa: E402

p = struct.pack
KINDS = {"vs": 1, "hs": 2, "ds": 3, "gs": 4, "ps": 5}


def shader(stage, seed, length=0x48 + 0x18):
    """(control, code) of a made-up shader."""
    code = p("<I", KINDS.get(stage, 0) << 10) + hashlib.sha256(b"%d" % seed).digest()
    control = bytearray(max(length, 0x60))
    control[:8] = nvn2.MAGIC
    control[0x30:0x34] = p("<I", len(control))
    control[0x44:0x48] = p("<I", len(code))
    control[0x56] = 5 if stage == "cs" else 6 if stage == "ts" else 0
    return bytes(control), code


def lz4(data):
    """data as one LZ4 block of literals."""
    out, n = bytearray([min(len(data), 15) << 4]), len(data) - 15
    while n >= 0:
        out.append(min(n, 255))
        n -= 255
    return bytes(out) + data


def glslc(*pairs, version=0xc9):
    head = bytearray(0xa8 + 0x98 * len(pairs))
    body = bytearray()
    for i, (control, code) in enumerate(pairs):
        at = 0xa8 + 0x98 * i
        struct.pack_into("<3I", head, at, len(control) + len(code), len(head) + len(body), 0)
        struct.pack_into("<4I", head, at + 0x30, 0, len(control), len(code), len(control))
        body += control + code
    head[:4] = b"\x91\x68\x86\x19"
    struct.pack_into("<I", head, 0x30, version)
    struct.pack_into("<I", head, 0x5c, len(head) + len(body))
    struct.pack_into("<I", head, 0x64, len(pairs))
    return bytes(head + body)


def bnsh(**stages):
    d = bytearray(0x200)
    d[:8] = b"BNSH\0\0\0\0"
    d[0x60:0x64] = b"grsc"
    struct.pack_into("<IQ", d, 0x7c, 1, 0x90)
    struct.pack_into("<Q", d, 0x90 + 0x10, 0x100)
    for slot, name in enumerate(nvn2.STAGES):
        if name not in stages:
            continue
        control, code = stages[name]
        record = len(d)
        struct.pack_into("<Q", d, 0x108 + 8 * slot, record)
        d += bytes(8) + p("<QQII", record + 0x20, record + 0x20 + len(control), len(code), len(control))
        d += control + code
    return bytes(d)


def sarc(members):
    names, body, entries = bytearray(), bytearray(), bytearray()
    for name, data in members:
        entries += p("<4I", 0, 0x1000000 | len(names) // 4, len(body), len(body) + len(data))
        names += name.encode() + bytes(4 - len(name) % 4)
        body += data
    start = 0x14 + 12 + len(entries) + 8 + len(names)
    head = b"SARC" + p("<HHII", 0x14, 0xfeff, start + len(body), start) + bytes(4)
    return head + b"SFAT" + p("<HHI", 12, len(members), 0x65) + entries + b"SFNT" + bytes(4) + names + body


def bahs(pairs):
    """pairs: [(vertex, fragment)] binaries of one program each."""
    binaries = [s for pair in pairs for s in pair]
    array = 0x40
    records = bytearray()
    entries_at = []
    for i in range(len(binaries)):
        entries_at.append(array + 8 + 0x20 * i + 0x10)
        records += p("<II", 0x20, i % 2) + bytes(0x18)
    programs = bytearray()
    for i in range(len(pairs)):
        programs += p("<4I", 16, 0, 3, 2 * i)
    head = bytearray(array) + p("<II", 8 + len(records), len(binaries)) + records
    head += p("<II", 8 + len(programs), len(pairs)) + programs
    controls = []
    for control, _ in binaries:
        controls.append(len(head))
        head += control
    code = bytearray()
    for i, (control, body) in enumerate(binaries):
        struct.pack_into("<IIIi", head, entries_at[i], len(code), 0, len(control),
                         controls[i] - entries_at[i])
        code += body + bytes(0x100 - len(body) % 0x100)
    head += bytes(-len(head) % 16)
    head[:4] = b"BAHS"
    struct.pack_into("<II", head, 0x18, len(code), len(head))
    return bytes(head + code)


def ndsr(vertex, pixel):
    d = bytearray(b"NDSR" + bytes(12 + 16 * 2 + 8 + 16))
    for i, (control, code) in enumerate((vertex, pixel)):
        at = len(d)
        d += control + code
        struct.pack_into("<4I", d, 0x10 + 16 * i, at, len(control) << 4, at + len(control), len(code))
    return bytes(d)


def sead(vertex, pixel):
    d = bytearray(16)
    at = []
    for part in (vertex[0], pixel[0], vertex[1], pixel[1]):
        at.append(len(d))
        d += part
    struct.pack_into("<4I", d, 0, *at)
    return bytes(d)


def rdb(entries):
    """entries: [(data, flags)]."""
    d = bytearray(b"PDRK0000" + p("<Q", 0x10))
    for data, flags in entries:
        if flags & 0x500000:
            packed = bytearray()
            for at in range(0, len(data), 0x4000):
                chunk = data[at:at + 0x4000]
                if flags & 0x500000 == 0x500000:
                    chunk = lz4(chunk)
                else:
                    chunk = zlib.compress(chunk)
                width = p("<H", len(chunk)) + bytes(8) if flags & 0x400000 else p("<I", len(chunk))
                packed += width + chunk
            data = bytes(packed) + bytes(12)
        head = bytearray(0x30)
        head[:8] = b"IDRK0000"
        struct.pack_into("<QQ", head, 8, 0x30 + len(data), len(data))
        struct.pack_into("<I", head, 0x2c, flags)
        d += head + data
    return bytes(d)


def chunked(data):
    packed = zlib.compress(data)
    head = p("<IIII", 0x10000, 1, len(data), len(packed) + 4)
    return head + bytes(0x80 - len(head)) + p("<I", len(packed)) + packed


def linkdata(entries):
    """(archive, index)."""
    data, index = bytearray(), bytearray()
    for plain, packed in entries:
        stored = chunked(plain) if packed else plain
        index += p("<4Q", len(data), len(plain), len(stored), int(packed))
        data += stored
    return bytes(data), bytes(index + p("<4Q", 0, 0, 0, 0))


def shn(shaders):
    data, gpu, words, back = bytearray(), bytearray(), [], []
    for control, code in shaders:
        control_at = len(data)
        data += control + bytes(-len(control) % 8)
        record = len(data)
        data += p("<QQ", len(gpu), control_at)
        gpu += code
        words.append(record)
        back.append(record + 8)
    table = p("<I", 2) + p("<iI", 1, len(words)) + p("<%dI" % len(words), *words) + \
        p("<iI", -1, len(back)) + p("<%dI" % len(back), *back)
    fields, body = [], bytearray()
    for i, block in enumerate((bytes(data), table, bytes(gpu))):
        stored = lz4(block) if i == 2 else block
        fields += [0x38 + len(body), len(stored), len(block)] + ([0, 0] if i != 1 else [])
        body += stored
    return b"SHN!" + p("<13I", *fields) + body


def kpka(blobs):
    head = b"KPKA" + p("<BBHII", 4, 0, 0, len(blobs), 0)
    at = 16 + 48 * len(blobs)
    table, body = bytearray(), bytearray()
    for data, method in blobs:
        stored = data
        if method == 1:
            packer = zlib.compressobj(wbits=-15)
            stored = packer.compress(data) + packer.flush()
        table += p("<IIQQQQQ", 0, 0, at + len(body), len(stored), len(data), method, 0)
        body += stored
    return head + table + body


def sdf(*pairs):
    return b"SDF\0" + b"".join(control + code for control, code in pairs)


def lslgs(control, code):
    return b"LSLGS" + bytes(3) + p("<I", len(code)) + code + p("<I", len(control)) + control


def unreal(entries, name="Lib.ushaderbytecode", version=11, pad=0):
    """entries: [(data, compressed)], as one shader archive in a pak."""
    table, payload = bytearray(), bytearray()
    for data, packed in entries:
        stored = lz4(data) if packed else data
        table += p("<QIIB", len(payload), len(stored), len(data), 0)
        payload += stored
    archive = p("<IIIII", 2, 0, 0, 0, len(entries)) + table + p("<II", 0, 0) + payload
    text = lambda s: p("<i", len(s) + 1) + s.encode() + b"\0"  # noqa: E731
    pak = bytearray(0x35) + archive + bytes(pad)
    listing = p("<I", 1) + text("Content/") + p("<I", 1) + text(name) + p("<i", 0)
    listing_at = len(pak)
    pak += listing
    encoded = p("<III", 0xc0000000, 0, len(archive))
    index = text("../") + p("<IQII", 1, 0, 0, 1) + p("<QQ", listing_at, len(listing)) + bytes(20)
    index += p("<I", len(encoded)) + encoded
    index_at = len(pak)
    pak += index + b"\0" + b"\xe1\x12\x6f\x5a" + p("<IQQ", version, index_at, len(index)) + bytes(20)
    return bytes(pak)


def nso(plain, packed=True):
    segments = [plain, b"rodata" * 4, b"data" * 4]
    head = bytearray(0x100)
    head[:4] = b"NSO0"
    body, address = bytearray(), 0
    flags = 0x38 | (7 if packed else 0)
    struct.pack_into("<I", head, 0x0c, flags)
    for i, segment in enumerate(segments):
        stored = lz4(segment) if packed else segment
        struct.pack_into("<III", head, 0x10 + 0x10 * i, 0x100 + len(body), address, len(segment))
        struct.pack_into("<I", head, 0x60 + 4 * i, len(stored))
        head[0xa0 + 0x20 * i:0xc0 + 0x20 * i] = hashlib.sha256(segment).digest()
        body += stored
        address += -(-len(segment) // 0x1000) * 0x1000
    return bytes(head + body)


def narc(members):
    image = b"".join(members)
    table, at = p("<I", len(members)), 0
    for member in members:
        table += p("<II", at, at + len(member))
        at += len(member)
    body = b"BTAF" + p("<I", 8 + len(table)) + table + b"GMIF" + p("<I", 8 + len(image)) + image
    return b"NARC" + p("<IIHH", 0, 16 + len(body), 16, 2) + body


def lz_camelot(data):
    """data as literals in Camelot's LZ, then the end mark."""
    out = bytearray(b"\x60\0\0\0")
    whole = len(data) // 8 * 8
    for at in range(0, whole, 8):
        out += b"\0" + data[at:at + 8]
    rest = data[whole:]
    out.append(-(0x80 >> len(rest)) & 0xff)
    return bytes(out + rest + b"\0\0")


def _adrp_add(at, reg, target):
    pages = (target >> 12) - (at >> 12)
    return p("<II", 0x90000000 | (pages & 3) << 29 | (pages >> 2 & 0x7ffff) << 5 | reg,
             0x91000000 | (target & 0xfff) << 10 | reg << 5 | reg)


def cra(members):
    """(archive, module): members [(name, data)] in a CRA archive and the
    module whose code and data hold its file table."""
    archive, sizes = bytearray(b"CRA." + bytes(12)), []
    for name, data in members:
        plain = data + bytes(-len(data) % 16)
        stored = o2n_cra.Cipher(name).encode(plain)
        total = o2n_cra.unscramble(name, stored)[1]
        sizes.append((name, len(data), len(archive), (total >> 32 ^ total) & 0xffffffff))
        archive += stored
    count = len(sizes) + 1
    table, sums = 0x1000, 0x2000
    records = bytearray()
    shifts = []
    for i, (name, size, offset, _) in enumerate([("", 0, 0, 0)] + sizes):
        shifts.append(len(records) - 18 * i)
        offset ^= 0xff00ff00ff
        records += p("<HBbIIB", 0, 0, -1, size ^ 0xff00ff00, offset & 0xffffffff, offset >> 32)
        records += bytes((i - c) & 0x7f for c in name.encode()) + b"\0"
        records += bytes(max(0, 18 * (i + 1) - len(records)))
    code = bytearray()
    code += _adrp_add(len(code) + 0x100, 8, table)
    code += p("<4I", 0x52800240 | 9, 0x78e0d800 | 8 << 5 | 10, 0x1b000000, 0x52800000 | 2 * count << 5)
    code += _adrp_add(len(code) + 0x100, 8, sums)
    code += p("<II", 0xd28e6aa0, 0xf2aaaca0)
    module = bytearray(0x3000)
    module[0x10:0x14] = b"NRO0"
    struct.pack_into("<I", module, 0x24, 0x1000)
    module[0x100:0x100 + len(code)] = code
    module[table:table + 2 * count] = p("<%dh" % count, *shifts)
    module[table + 2 * count:table + 2 * count + len(records)] = records
    module[sums:sums + 4 * count] = p("<%dI" % count, 0, *(s[3] for s in sizes))
    return bytes(archive), bytes(module)


def fixtures():
    """({RomFS path: bytes}, main's image, module, how many shaders)."""
    n = iter(range(1, 999))
    s = lambda stage: shader(stage, next(n))  # noqa: E731
    romfs = {}
    main = b"\0" * 32 + glslc(s("vs"), s("ps")) + bnsh(vs=s("vs"), ps=s("ps"), cs=s("cs"))
    romfs["a/pack.sarc"] = sarc([("one.sharcb", bahs([(s("vs"), s("ps")), (s("vs"), s("ps"))])),
                                 ("agl_ndsr.pck", ndsr(s("vs"), s("ps")))])
    romfs["a/prim.bin"] = sead(s("vs"), s("ps"))
    romfs["a/res.fdata"] = rdb([(b"_S2G" + glslc(s("cs")), 0), (b"_DOK" + glslc(s("vs")), 0x100000),
                                (b"_DOK" + glslc(s("ps")), 0x400000), (b"_S2G" + glslc(s("gs")), 0x500000),
                                (b"????" + glslc(s("hs")), 0)])
    romfs["LD_A.BIN"], romfs["LI_A.IDX"] = linkdata([(glslc(s("ds")), True), (glslc(s("cs")), False)])
    romfs["b/fx.shdr"] = shn([s("vs"), s("ps")])
    romfs["b/plain.bin"] = bytes(7) + glslc(s("cs"), s("ts")) + glslc(s("cs"), version=1)
    romfs["b/big.gz"] = chunked(glslc(s("cs")))
    romfs["c/re.pak"] = kpka([(sdf(s("vs"), s("ps")), 0), (glslc(s("cs")), 1), (bytes(80), 7)])
    romfs["c/ue.pak"] = unreal([(lslgs(*s("ps")), False), (glslc(s("cs")), True)])
    romfs["c/old.pak"] = unreal([(glslc(s("cs")), False)], version=9)
    romfs["c/empty"] = b""
    romfs["d.cra"], module = cra([("data/arc.narc", narc([glslc(s("vs"), s("ps")),
                                                         lz_camelot(bnsh(cs=s("cs")))])),
                                  ("data/one.bin", glslc(s("cs")))])
    # 33 to translate: all but the entry rdb() leaves packed (hs) and the task shader.
    return romfs, main, module, 33


class Extractor(unittest.TestCase):
    def run_tool(self, folder, out, *extra):
        return subprocess.run([sys.executable, str(SHADERS / "o2n_shextract.py"), "-j", "2", *extra,
                               str(folder / "exefs"), str(folder / "romfs"), str(out)],
                              capture_output=True, text=True, timeout=120)

    def test_every_container(self):
        romfs, main, module, count = fixtures()
        with tempfile.TemporaryDirectory() as td:
            td = Path(td)
            for name, data in list(romfs.items()) + [("../exefs/main", nso(main)),
                                                     ("../modules/game.nro", module)]:
                path = td / "romfs" / name
                (td / "romfs").mkdir(exist_ok=True)
                path.parent.mkdir(parents=True, exist_ok=True)
                path.resolve().parent.mkdir(parents=True, exist_ok=True)
                path.resolve().write_bytes(data)
            r = self.run_tool(td, td / "out")
            self.assertEqual(r.returncode, 0, r.stderr)
            rows = [x.split("\t") for x in (td / "out" / "shaders.tsv").read_text().splitlines()[1:]]
            self.assertEqual(len(rows), count, r.stdout)
            for key, stage, part, offset, nctl, ncode, _ in rows:
                blob = (td / "out" / "parts" / part).read_bytes()[int(offset):]
                control, code = blob[:int(nctl)], blob[int(nctl):int(nctl) + int(ncode)]
                self.assertEqual(nvn2.key(control, code), key)
                self.assertEqual(nvn2.stage(control, code), stage)
            summary = (td / "out" / "summary.txt").read_text()
            for why in ("stage ts (no translation)", "KPKA entry (unsupported compression 7)",
                        "Unreal pak of version 9 (only 10 and 11 are read): read as plain data"):
                self.assertIn(why, summary)
            programs = (td / "out" / "programs.tsv").read_text().splitlines()
            self.assertEqual(programs[0], "vs\ths\tds\tgs\tps")
            self.assertEqual(len(programs) - 1, 7)

    def test_damaged_main(self):
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "main"
            path.write_bytes(nso(b"x" * 64)[:-3])
            with self.assertRaisesRegex(ValueError, "cut short"):
                files.nso_image(str(path))


class Cra(unittest.TestCase):
    def test_round_trip(self):
        plain = bytes(range(256)) * 2
        for i in range(64):
            name = "dir/%c%c_x.bin" % (65 + i % 26, 97 + i // 26)
            stored = o2n_cra.Cipher(name).encode(plain)
            self.assertNotEqual(stored, plain)
            self.assertEqual(o2n_cra.unscramble(name, stored)[0], plain)


if __name__ == "__main__":
    unittest.main()
