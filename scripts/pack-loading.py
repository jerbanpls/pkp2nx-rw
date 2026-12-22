#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Packs assets/loading/light.png and dark.png (1280x720) for the runtime:
src/runtime/pictures/loading_*.bin (src/common/loading.c reads them).
Run it after a change of a picture. --check: only tell whether they match. Needs Pillow."""
import os, struct, sys
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SIZE = (1280, 720)


def lz4(data):
    """One LZ4 block (greedy, the format's end rules)."""
    out, table, at, anchor, end = bytearray(), {}, 0, 0, len(data)

    def put(literals, match, offset):
        n, m = len(literals), match - 4 if match else 0
        out.append(min(n, 15) << 4 | min(m, 15))
        for v in (n,):
            if v >= 15:
                out.extend(b"\xff" * ((v - 15) // 255) + bytes([(v - 15) % 255]))
        out.extend(literals)
        if match:
            out.extend(struct.pack("<H", offset))
            if m >= 15:
                out.extend(b"\xff" * ((m - 15) // 255) + bytes([(m - 15) % 255]))

    while at < end - 12:
        key, seen = data[at:at + 4], None
        seen, table[key] = table.get(key), at
        if seen is None or at - seen > 65535:
            at += 1
            continue
        n = 4
        while at + n < end - 5 and data[at + n] == data[seen + n]:
            n += 1
        put(data[anchor:at], n, at - seen)
        at += n
        anchor = at
    put(data[anchor:], 0, 0)
    return bytes(out)


def pack(png):
    img = Image.open(png).convert("RGB")
    if img.size != SIZE:
        sys.exit("%s is %dx%d, not %dx%d" % (png, *img.size, *SIZE))
    img = img.quantize(256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    rgb = img.getpalette()[:768]
    rgb += [0] * (768 - len(rgb))
    palette = b"".join(bytes(rgb[i:i + 3]) + b"\xff" for i in range(0, 768, 3))
    return b"PKL1" + palette + lz4(img.tobytes())


def main():
    bad = False
    for name in ("light", "dark"):
        data = pack(os.path.join(ROOT, "assets/loading", name + ".png"))
        path = os.path.join(ROOT, "src/runtime/pictures", "loading_%s.bin" % name)
        if "--check" in sys.argv[1:]:
            same = os.path.exists(path) and open(path, "rb").read() == data
            print(path, "matches" if same else "differs: run scripts/pack-loading.py")
            bad |= not same
        else:
            os.makedirs(os.path.dirname(path), exist_ok=True)
            open(path, "wb").write(data)
            print(path, len(data))
    sys.exit(bad)


if __name__ == "__main__":
    main()
