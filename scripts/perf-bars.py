#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The bar charts of docs/performance.md and the website, from scripts/perf-bars.json.

usage: scripts/perf-bars.py --out docs/img

Each row of a chart has one number per console (or for the shader pack), in the order of `series`. Writes
FILE-light.svg and FILE-dark.svg: still pictures, since GitHub shows no scripts, so the
pages have a table with the same numbers beside each.
"""
import argparse
import json
from html import escape
from pathlib import Path

THEMES = {
    "light": {"bg": "#ffffff", "text": "#191919", "text2": "#666666", "grid": "#e6e6e6",
              "v1": "#257de0", "lite": "#f47230", "v2": "#1baf7a", "pack": "#257de0"},
    "dark": {"bg": "#191919", "text": "#efefef", "text2": "#9c9c9c", "grid": "#333333",
             "v1": "#338ced", "lite": "#e76624", "v2": "#199e70", "pack": "#338ced"}}
NAMES = {"v1": "Switch V1", "lite": "Switch Lite", "v2": "Switch V2", "pack": "Shader Pack"}
WIDTH, LEFT, RIGHT = 720, 190, 64
BAR, GAP, BETWEEN = 16, 2, 14


def draw(chart, theme):
    color = THEMES[theme]
    series, unit, plot = chart["series"], chart["unit"], WIDTH - LEFT - RIGHT
    group = len(series) * (BAR + GAP) - GAP
    top = 84 if len(series) > 1 else 64
    bottom = top + len(chart["rows"]) * (group + BETWEEN)
    height = bottom + 48
    out = []

    def text(x, y, words, size=12, ink="text2", more=""):
        out.append('<text x="%.1f" y="%.1f" font-size="%d" fill="%s"%s>%s</text>'
                   % (x, y, size, color[ink], more, escape(words)))

    said = "; ".join("%s: %s" % (row[0], ", ".join("%s %s%s" % (NAMES[s], v, unit)
                                                   for s, v in zip(series, row[1:])))
                     for row in chart["rows"])
    out.append('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" width="%d" height="%d" '
               'font-family="system-ui,-apple-system,Segoe UI,sans-serif" role="img" aria-label="%s">'
               % (WIDTH, height, WIDTH, height, escape(chart["title"] + ". " + said, quote=True)))
    out.append('<rect width="%d" height="%d" fill="%s"/>' % (WIDTH, height, color["bg"]))
    text(16, 24, chart["title"], 15, "text", ' font-weight="600"')
    text(16, 43, chart["sub"])
    if len(series) > 1:
        for i, name in enumerate(series):
            out.append('<rect x="%d" y="55" width="11" height="11" rx="2" fill="%s"/>'
                       % (LEFT + i * 110, color[name]))
            text(LEFT + i * 110 + 17, 65, NAMES[name], ink="text")
    for value in range(0, chart["max"] + 1, chart["step"]):
        x = LEFT + plot * value / chart["max"]
        out.append('<line x1="%.1f" x2="%.1f" y1="%d" y2="%d" stroke="%s"/>'
                   % (x, x, top - 8, bottom, color["grid"]))
        text(x, bottom + 15, "%d" % value, 11, more=' text-anchor="middle"')
    y = top
    for row in chart["rows"]:
        text(LEFT - 10, y + group / 2 + 4, row[0], 12, "text", ' text-anchor="end"')
        for name, value in zip(series, row[1:]):
            end = plot * value / chart["max"]
            # Square at the start, rounded at the end.
            out.append('<path d="M%d %.1fh%.1fa4 4 0 0 1 4 4v%da4 4 0 0 1 -4 4h-%.1fz" fill="%s"/>'
                       % (LEFT, y, end - 4, BAR - 8, end - 4, color[name]))
            text(LEFT + end + 6, y + 12, "%s%s" % (value, unit), 12, "text")
            y += BAR + GAP
        y += BETWEEN - GAP
    text(16, height - 12, chart["note"], 11)
    return "\n".join(out + ["</svg>"]) + "\n"


def main():
    args = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    args.add_argument("--out", type=Path, required=True)
    folder = args.parse_args().out
    for chart in json.loads(Path(__file__).with_suffix(".json").read_text(encoding="utf-8")):
        for theme in THEMES:
            (folder / ("%s-%s.svg" % (chart["file"], theme))).write_text(draw(chart, theme), encoding="utf-8")


if __name__ == "__main__":
    main()
