#!/usr/bin/env python3
"""Charts and tables for docs/performance.md from scripts/perf-summary.py's sessions.json.

usage: scripts/perf-charts.py sessions.json --out DIR
Console folders named lite* are drawn as Switch Lite, all others as Switch V1.
Writes perf-fps-{light,dark}.svg, perf-slow-{light,dark}.svg,
perf-gpu-{light,dark}.svg and tables.md. Static SVG (GitHub shows no
scripts), so every chart has a table beside it in the page.
"""
import argparse
import json
from pathlib import Path

THEMES = {
    "light": {"bg": "#ffffff", "text": "#191919", "text2": "#666666", "grid": "#e6e6e6",
              "ref": "#999999", "v1": "#257de0", "lite": "#f47230"},
    "dark": {"bg": "#191919", "text": "#efefef", "text2": "#9c9c9c", "grid": "#333333",
             "ref": "#777777", "v1": "#338ced", "lite": "#e76624"},
}
NAMES = {"v1": "Switch V1", "lite": "Switch Lite"}
W, H = 720, 320
L, R, T, B = 56, 110, 60, 44


def console_of(s):
    return "lite" if s["console"].startswith("lite") else "v1"


def dot_chart(rows, key, theme, title, ymin, ymax, ticks, unit, ref=None, ref_label=""):
    t = THEMES[theme]
    pw, ph = W - L - R, H - T - B
    xs = lambda i: L + (i + 0.5) * pw / len(rows)
    ys = lambda v: T + ph - (min(max(v, ymin), ymax) - ymin) / (ymax - ymin) * ph
    o = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" '
         f'font-family="system-ui,-apple-system,Segoe UI,sans-serif" role="img" aria-label="{title}">',
         f'<rect width="{W}" height="{H}" fill="{t["bg"]}"/>',
         f'<text x="{L}" y="22" font-size="14" font-weight="600" fill="{t["text"]}">{title}</text>']
    for v in ticks:
        y = ys(v)
        o.append(f'<line x1="{L}" x2="{L + pw}" y1="{y:.1f}" y2="{y:.1f}" stroke="{t["grid"]}" stroke-width="1"/>')
        o.append(f'<text x="{L - 8}" y="{y + 4:.1f}" font-size="11" text-anchor="end" fill="{t["text2"]}">{v}{unit}</text>')
    if ref is not None:
        y = ys(ref)
        o.append(f'<line x1="{L}" x2="{L + pw}" y1="{y:.1f}" y2="{y:.1f}" stroke="{t["ref"]}" stroke-width="1.5" stroke-dasharray="5 4"/>')
        o.append(f'<text x="{L + pw + 6}" y="{y + 4:.1f}" font-size="11" fill="{t["text2"]}">{ref_label}</text>')
    o.append(f'<text x="{L + pw / 2}" y="{H - 10}" font-size="11" text-anchor="middle" fill="{t["text2"]}">'
             f'game sessions in the order played (Dec 16-17, 2026), {len(rows)} in all</text>')
    last = {}
    for i, s in enumerate(rows):
        c = console_of(s)
        v = s[key]
        if v is None:
            continue
        x, y = xs(i), ys(v)
        mark = (f'<circle cx="{x:.1f}" cy="{y:.1f}" r="4.5" fill="{t[c]}" stroke="{t["bg"]}" stroke-width="2">'
                if c == "v1" else
                f'<rect x="{x - 4.5:.1f}" y="{y - 4.5:.1f}" width="9" height="9" rx="1.5" fill="{t[c]}" stroke="{t["bg"]}" stroke-width="2">')
        tag = "circle" if c == "v1" else "rect"
        o.append(mark + f'<title>{NAMES[c]}, {s["pull"]}: {v}{unit}</title></{tag}>')
        last[c] = (x, y)
    # Legend (shape + colour + name: identity is never colour alone).
    for k, c in enumerate(("v1", "lite")):
        lx, ly = L + k * 120, 42
        if c == "v1":
            o.append(f'<circle cx="{lx + 5}" cy="{ly}" r="5" fill="{t[c]}"/>')
        else:
            o.append(f'<rect x="{lx}" y="{ly - 5}" width="10" height="10" rx="1.5" fill="{t[c]}"/>')
        o.append(f'<text x="{lx + 16}" y="{ly + 4}" font-size="12" fill="{t["text"]}">{NAMES[c]}</text>')
    o.append("</svg>")
    return "\n".join(o)


def wavg(rows, key):
    num = sum(s[key] * s["frames"] for s in rows if s[key] is not None)
    den = sum(s["frames"] for s in rows if s[key] is not None)
    return num / den if den else 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("sessions")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    rows = json.load(open(a.sessions))
    order = lambda s: (s["pull"].replace("-r9", "-r09").replace("-r2-", "-r02"), s["console"])
    rows.sort(key=lambda s: (s["pull"][:10], int("".join(ch for ch in s["pull"].split("-r")[1][:2] if ch.isdigit()) or 0), s["console"]))
    for s in rows:
        s["slow_pct"] = round(100 * (1 - s["share_on_time"]), 1) if s["share_on_time"] is not None else None
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    for th in THEMES:
        (out / f"perf-fps-{th}.svg").write_text(dot_chart(
            rows, "avg_fps", th, "Average frame rate per session (fps limit 30)", 15, 31,
            [15, 20, 25, 30], "", ref=30, ref_label="30 fps target"))
        (out / f"perf-slow-{th}.svg").write_text(dot_chart(
            rows, "slow_pct", th, "Frames that missed the 30 fps beat (over 34 ms), % per session",
            0, 40, [0, 10, 20, 30, 40], "%"))
        (out / f"perf-gpu-{th}.svg").write_text(dot_chart(
            rows, "gpu_busy_ms", th, "GPU busy per frame, ms (budget 33.3 ms at 30 fps)", 0, 35,
            [0, 10, 20, 30], " ms", ref=33.3, ref_label="33.3 ms budget"))
    # Tables.
    md = []
    md.append("| | Switch V1 | Switch Lite |\n|---|---|---|")
    by = {c: [s for s in rows if console_of(s) == c] for c in ("v1", "lite")}
    def cell(c, f):
        return f(by[c])
    lines = [
        ("Sessions", lambda r: str(len(r))),
        ("Play time logged", lambda r: f"{sum(s['minutes'] for s in r) / 60:.1f} h"),
        ("Average frame rate", lambda r: f"{1000 / wavg(r, 'avg_frame_ms'):.1f} fps"),
        ("Average frame time", lambda r: f"{wavg(r, 'avg_frame_ms'):.1f} ms"),
        ("Frames on the 30 fps beat (34 ms or less)", lambda r: f"{100 * wavg(r, 'share_on_time'):.1f}%"),
        ("Frames over 50 ms (a visible hitch)", lambda r: f"{100 * wavg(r, 'share_over_50ms'):.2f}%"),
        ("GPU busy per frame", lambda r: f"{wavg(r, 'gpu_busy_ms'):.1f} ms of 33.3"),
    ]
    for name, f in lines:
        md.append(f"| {name} | {cell('v1', f)} | {cell('lite', f)} |")
    hist_keys = ["<20", "20-34", "34-50", "50-67", "67-100", "100-200", "200+"]
    md.append("\n| Frame time | " + " | ".join(hist_keys) + " |\n|---|" + "---|" * len(hist_keys))
    for c in ("v1", "lite"):
        tot = {k: sum(s["hist"][k] for s in by[c]) for k in hist_keys}
        n = sum(tot.values())
        md.append(f"| {NAMES[c]} | " + " | ".join(f"{100 * tot[k] / n:.2f}%" for k in hist_keys) + " |")
    md.append("\n| Session | Console | Runtime build | Minutes | Avg fps | Avg frame ms | Over 34 ms | Over 50 ms | GPU ms | Render | Scene size range seen | Clocks at boot (CPU/GPU/mem MHz) |\n|---|---|---|---|---|---|---|---|---|---|---|---|")
    for s in rows:
        c = s["clocks_boot"] or {}
        md.append(f"| {s['pull']} | {NAMES[console_of(s)]} | {s['build'][:8]} | {s['minutes']} | {s['avg_fps']} | "
                  f"{s['avg_frame_ms']} | {s['slow_pct']}% | {100 * s['share_over_50ms']:.2f}% | {s['gpu_busy_ms']} | "
                  f"{s['render']} | {s['scene_min']} to {s['scene_max']} | {c.get('cpu')}/{c.get('gpu')}/{c.get('mem')} |")
    (out / "tables.md").write_text("\n".join(md) + "\n")
    print("ok", len(rows))


if __name__ == "__main__":
    main()
