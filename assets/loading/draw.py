#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Draws the two loading pictures, light.png and dark.png (1280x720), next to this file.

Everything is our own: flowers, leaves, block hills. The space of the moving bar
(BAR in scripts/pack-loading.py) stays free. Needs Pillow and a bold font file:
    draw.py FONT.otf
The pictures can be replaced by any 1280x720 PNG; run scripts/pack-loading.py after."""
import math, os, random, sys
from PIL import Image, ImageDraw, ImageFont

W, H, S = 1280, 720, 3  # drawn three times as large, then scaled down

THEMES = {
    "light": dict(
        sky=["#bfe9ff", "#cbeeff", "#d9f3fb", "#e7f7f1", "#f5f9e2", "#fff6d6"],
        orb="#fff3b0", halo=["#fff9dc", "#fdf6cf"], cloud="#ffffff",
        hills=[("#bfe6b0", "#a9dba0"), ("#9bd68b", "#86c97a"), ("#7cc56b", "#68b35d")],
        soil=["#e2c199", "#d3ab7f", "#c49a6e"],
        leaf=["#5fb765", "#7ccf74", "#4aa35c"], stem="#4aa35c",
        flowers=[("#ff9ec4", "#ffd35c"), ("#ffffff", "#ffc83d"), ("#ffb86b", "#fff1a8"),
                 ("#c5a3ff", "#ffe27a"), ("#ff8b8b", "#fff0b3"), ("#8fd0ff", "#fff3a0")],
        petal=["#ffc2d9", "#ffe0ec", "#ffd7a8"], ink="#4f7a52", ink_edge="#ffffff", glow=None),
    "dark": dict(
        sky=["#171a3a", "#1d2147", "#252a57", "#2f3468", "#3c3f77", "#4a4a84"],
        orb="#fdf3cf", halo=["#2b2f60", "#34386d"], cloud="#333a70",
        hills=[("#2f5560", "#294a56"), ("#27504f", "#214545"), ("#1e4440", "#193937")],
        soil=["#4a4157", "#3d364b", "#332d41"],
        leaf=["#2f7a63", "#3c9274", "#286852"], stem="#2f7a63",
        flowers=[("#f28bb8", "#ffe08a"), ("#dfe6ff", "#ffd76a"), ("#f7a76c", "#fff0b0"),
                 ("#a88bf0", "#ffe58f"), ("#ec7f8d", "#ffeab0"), ("#7cc0f5", "#fff2a6")],
        petal=["#d98bb4", "#b9a4ee", "#f0b98f"], ink="#fdf3cf", ink_edge="#2a2e5c", glow="#fff2a6"),
}


class Pen:
    def __init__(self, seed):
        self.img = Image.new("RGB", (W * S, H * S))
        self.d = ImageDraw.Draw(self.img)
        self.r = random.Random(seed)

    def dot(self, x, y, r, c):
        self.d.ellipse([(x - r) * S, (y - r) * S, (x + r) * S, (y + r) * S], fill=c)

    def box(self, x, y, w, h, r, c):
        self.d.rounded_rectangle([x * S, y * S, (x + w) * S, (y + h) * S], r * S, fill=c)

    def poly(self, pts, c):
        self.d.polygon([(x * S, y * S) for x, y in pts], fill=c)

    def leaf(self, x, y, size, angle, c, vein=None):
        """A pointed leaf that starts at x, y."""
        a, up, down = math.radians(angle), [], []
        for i in range(17):
            t = i / 16
            half = size * 0.26 * math.sin(math.pi * t ** 0.8)
            px, py = x + math.cos(a) * size * t, y + math.sin(a) * size * t
            up.append((px - math.sin(a) * half, py + math.cos(a) * half))
            down.append((px + math.sin(a) * half, py - math.cos(a) * half))
        self.poly(up + down[::-1], c)
        if vein:
            self.d.line([(x * S, y * S), ((x + math.cos(a) * size * .8) * S, (y + math.sin(a) * size * .8) * S)],
                        fill=vein, width=max(1, int(size * .04 * S)))

    def flower(self, x, y, r, petal, heart, turn=0, n=5):
        edge = shade(petal, .88)
        for k in range(n):
            a = math.radians(turn + 360 * k / n)
            self.dot(x + math.cos(a) * r * .62, y + math.sin(a) * r * .62 + r * .05, r * .47, edge)
        for k in range(n):
            a = math.radians(turn + 360 * k / n)
            self.dot(x + math.cos(a) * r * .60, y + math.sin(a) * r * .60, r * .44, petal)
        self.dot(x, y, r * .34, shade(heart, .9))
        self.dot(x, y - r * .03, r * .30, heart)

    def tulip(self, x, y, r, c):
        self.box(x - r * .6, y - r * .5, r * 1.2, r * 1.2, r * .55, shade(c, .9))
        for dx in (-.6, 0, .6):
            self.leaf(x + dx * r * .75, y + r * .3, r * 1.5, -90 + dx * 14, c)
        self.box(x - r * .6, y - r * .3, r * 1.2, r * .9, r * .45, c)


def shade(c, f):
    return "#%02x%02x%02x" % tuple(min(255, int(int(c[i:i + 2], 16) * f)) for i in (1, 3, 5))


def hill(p, base, amp, top, side, soil, seed, block, rough=.3):
    """A row of round-edged blocks in steps, grass on top."""
    r, x, level = random.Random(seed), -block / 2, 0
    while x < W:
        want = amp * (.5 + .5 * math.cos((x - W / 2) / W * 2 * math.pi + math.pi))
        level = round((want + r.choice((-rough, 0, rough)) * block) / (block / 2)) * (block / 2)
        y = base - level
        p.box(x, y, block + 1, H - y + 40, 9, soil[0])
        for row in range(1, 6):
            p.box(x + 7, y + row * block * .62, block - 14, 6, 3, soil[1])
        p.box(x, y, block + 1, block * .46, 9, side)
        p.box(x, y, block + 1, block * .30, 9, top)
        x += block


def bush(p, t, cx, cy, spread, count, big, seed, lean):
    """A bunch of flowers with leaves, biggest in the middle."""
    r = random.Random(seed)
    for _ in range(int(count * 1.6)):
        a = r.uniform(-172, -8)
        p.leaf(cx + r.uniform(-spread, spread) * .8, cy + r.uniform(-6, 26), r.uniform(.7, 1.25) * big * 1.7,
               a + lean, r.choice(t["leaf"]), shade(t["leaf"][1], 1.12))
    spots = []
    for _ in range(4000):
        if len(spots) >= count:
            break
        u = r.uniform(-1, 1)
        x, y = cx + u * spread, cy - r.uniform(-.1, 1) * spread * .72 * (1 - .6 * abs(u))
        size = big * r.uniform(.55, 1) * (1.1 - .4 * abs(u))
        if all(math.hypot(x - a, y - b) > (size + c) * .84 for a, b, c in spots):
            spots.append((x, y, size))
    for i, (x, y, size) in enumerate(sorted(spots, key=lambda s: s[1])):
        petal, heart = t["flowers"][i * 5 % len(t["flowers"])] if i % 7 else t["flowers"][1]
        if i % 6 == 4:
            p.d.line([(x * S, y * S), (x * S, (y + size * 2) * S)], fill=t["stem"], width=int(size * .16 * S))
            p.tulip(x, y, size * .8, petal)
        else:
            p.flower(x, y, size, petal, heart, r.uniform(0, 72), 5 if i % 3 else 6)


def garland(p, t, x0, x1, y0, sag, seed):
    r = random.Random(seed)
    n = 46
    pts = [(x0 + (x1 - x0) * i / n, y0 + sag * math.sin(math.pi * i / n)) for i in range(n + 1)]
    p.d.line([(x * S, y * S) for x, y in pts], fill=t["stem"], width=4 * S, joint="curve")
    for i, (x, y) in enumerate(pts):
        p.leaf(x, y, r.uniform(20, 32), 90 + (48 if i % 2 else -48) + r.uniform(-14, 14), t["leaf"][i % 3])
    for i, (x, y) in enumerate(pts[3:-2:6]):
        petal, heart = t["flowers"][(i + seed) % len(t["flowers"])]
        p.flower(x, y + 3, 17 + (i % 3) * 3, petal, heart, i * 31)


def draw(name, font):
    t, dark, p = THEMES[name], name == "dark", Pen(7)
    band = H * .82 / len(t["sky"])
    p.box(0, 0, W, H, 0, t["sky"][-1])
    for i in range(len(t["sky"]) - 1, -1, -1):  # wavy bands of sky
        edge = [(x, (i + 1) * band + 10 * math.sin(x / 150 + i * 1.3)) for x in range(0, W + 20, 20)]
        p.poly([(0, 0), (W + 20, 0)] + edge[::-1], t["sky"][i])
    ox, oy = (1010, 176) if dark else (268, 176)
    if dark:
        for _ in range(110):
            x, y, r = p.r.uniform(0, W), p.r.uniform(0, 430), p.r.choice((1, 1, 1.5, 2.2))
            p.dot(x, y, r, p.r.choice(("#fdf3cf", "#c9d0ff", "#8f98d8")))
    p.dot(ox, oy, 92, t["halo"][1]); p.dot(ox, oy, 76, t["halo"][0]); p.dot(ox, oy, 56, t["orb"])
    if dark:
        for dx, dy, r in ((-18, -12, 10), (16, 14, 13), (18, -22, 6), (-14, 24, 7)):
            p.dot(ox + dx, oy + dy, r, "#efe0b0")
    for x, y, k in ((150, 300, 1), (1010, 250, 1.15), (690, 150, .7)) if not dark else ((190, 260, 1), (760, 170, .75)):
        for dx, dy, r in ((-52, 6, 26), (-20, -10, 36), (20, -4, 32), (52, 8, 24)):
            p.dot(x + dx * k, y + dy * k, r * k, t["cloud"])
        p.box(x - 78 * k, y + 2 * k, 156 * k, 32 * k, 16 * k, t["cloud"])
    hill(p, 560, 120, *t["hills"][0], [t["soil"][0], t["soil"][1]], 3, 64)
    hill(p, 625, 95, *t["hills"][1], [t["soil"][1], t["soil"][2]], 5, 72)
    hill(p, 672, 26, *t["hills"][2], [t["soil"][2], shade(t["soil"][2], .9)], 9, 80, .12)
    for x, k in ((330, 0), (430, 2), (560, 3), (690, 1), (820, 4), (930, 5)):  # small ones on the grass
        y = 622 + (k * 37 % 22)
        p.d.line([(x * S, y * S), (x * S, (y + 40) * S)], fill=t["stem"], width=4 * S)
        p.leaf(x, y + 32, 22, -35, t["leaf"][k % 3]); p.leaf(x, y + 34, 22, -145, t["leaf"][(k + 1) % 3])
        p.flower(x, y, 15, *t["flowers"][k], turn=k * 20)
    bush(p, t, 118, 668, 235, 26, 44, 11, 8)
    bush(p, t, 1165, 668, 240, 27, 45, 23, -8)
    garland(p, t, -30, 470, -6, 74, 1); garland(p, t, 810, 1310, -6, 74, 4); garland(p, t, 440, 840, -10, 44, 2)
    for _ in range(24):  # petals in the air
        x, y = p.r.uniform(60, W - 60), p.r.uniform(120, 560)
        if not (380 < x < 900 and 300 < y < 510):
            p.leaf(x, y, p.r.uniform(11, 19), p.r.uniform(0, 360), p.r.choice(t["petal"]))
    if t["glow"]:
        for _ in range(26):
            x, y = p.r.uniform(40, W - 40), p.r.uniform(330, 650)
            if not (380 < x < 900 and 300 < y < 510):
                p.dot(x, y, 6, "#6d6f86"); p.dot(x, y, 3.2, t["glow"])
    f = ImageFont.truetype(font, 92 * S)
    text = "Loading"
    x = W * S / 2 - sum(f.getlength(c) for c in text) / 2 - 3 * S * (len(text) - 1)
    for layer in (18, 5):  # a round edge, then the letters, each a little up or down
        at = x
        for i, c in enumerate(text):
            y = (370 + (-7 if i % 2 else 5)) * S
            p.d.text((at, y), c, font=f, anchor="lm", fill=t["ink_edge"] if layer == 18 else t["ink"],
                     stroke_width=layer * S // 2 + S, stroke_fill=t["ink_edge"] if layer == 18 else t["ink"])
            at += f.getlength(c) + 6 * S
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), name + ".png")
    p.img.resize((W, H), Image.LANCZOS).save(out, optimize=True)
    print(out)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    for theme in THEMES:
        draw(theme, sys.argv[1])
