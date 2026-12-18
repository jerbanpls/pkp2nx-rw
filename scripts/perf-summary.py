#!/usr/bin/env python3
"""Performance summary of PKP2NX runtime logs (last.log / prev.log).

usage: scripts/perf-summary.py LOGS_DIR --out DIR

LOGS_DIR holds one folder per log pull, each with a folder per console
(for example logs/2026-12-17-r26/v1/last.log), copied from
sdmc:/switch/ounce2nx/games/pokopia/logs/.

Reads every */<console>/{last,prev}.log under LOGS_DIR, keeps each game
session once (prev.log of one pull is often last.log of the one before),
and writes sessions.json and sessions.csv with, per session: console,
build, firmware, settings, mode, clocks at boot, and from the runtime's
600-frame pacing reports: average FPS, frame-time spread, GPU busy and the
scene size range. The first report (loading) is left out of the averages.
"""
import argparse
import csv
import hashlib
import json
import re
from pathlib import Path

WIN = re.compile(r"frame pacing: frames (\d+)-(\d+): ([\d.]+) ms between presents on average; "
                 r"under 20 ms (\d+), 20-34 (\d+), 34-50 (\d+), 50-67 (\d+), 67-100 (\d+), "
                 r"100-200 (\d+), 200 or more (\d+)")
GPU = re.compile(r"frame pacing: GPU busy ([\d.]+) ms a frame \(")
SCENE = re.compile(r"frame pacing: scene size .* in (\d+) frames: smallest (\d+)x(\d+), "
                   r"largest (\d+)x(\d+), last (\d+)x(\d+)")
CLOCKS = re.compile(r"clocks at boot: CPU (\d+) MHz, GPU (\d+) MHz, memory (\d+) MHz")
BUILD = re.compile(r"runtime, based on Ounce2NX \(build ([0-9a-f]+)\)|Ounce2NX .*\(build ([0-9a-f]+)\)")
FW = re.compile(r"^I firmware ([\d.]+)")
SET = re.compile(r"^I settings: (.*)")
SET2 = re.compile(r"^I settings:   (.*)")
OPT = re.compile(r"^I option (texcap:[\w]+): on ")
MODE = re.compile(r"operation mode (\d) \((\w+)\)")
EXEFS = re.compile(r"exefs .*\(version (\d+)\)")
BUCKETS = ["<20", "20-34", "34-50", "50-67", "67-100", "100-200", "200+"]


def parse(path: Path):
    text = path.read_text(errors="replace").splitlines()
    if not any("frame pacing: frames" in l for l in text):
        return None
    s = {"file": str(path), "console": path.parent.name, "pull": path.parent.parent.name,
         "windows": [], "gpu_ms": [], "scene": [], "texcap": [], "modes": set()}
    settings = {}
    for line in text:
        if m := BUILD.search(line):
            s.setdefault("build", m.group(1) or m.group(2))
        elif m := FW.search(line):
            s.setdefault("firmware", m.group(1))
        elif m := SET2.match(line):
            settings.update(kv(m.group(1)))
        elif m := SET.match(line):
            settings.update(kv(m.group(1)))
        elif m := CLOCKS.search(line):
            s.setdefault("clocks_boot", {"cpu": int(m.group(1)), "gpu": int(m.group(2)),
                                         "mem": int(m.group(3))})
        elif m := OPT.search(line):
            s["texcap"].append(m.group(1))
        elif m := MODE.search(line):
            s["modes"].add(m.group(2))
        elif m := EXEFS.search(line):
            s.setdefault("exefs_version", int(m.group(1)))
        elif m := WIN.search(line):
            g = m.groups()
            s["windows"].append({"from": int(g[0]), "to": int(g[1]), "ms": float(g[2]),
                                 "hist": [int(x) for x in g[3:]]})
        elif m := GPU.search(line):
            s["gpu_ms"].append(float(m.group(1)))
        elif m := SCENE.search(line):
            g = [int(x) for x in m.groups()]
            s["scene"].append({"min": (g[1], g[2]), "max": (g[3], g[4])})
    s["settings"] = settings
    s["modes"] = sorted(s["modes"])
    # One session = one boot: the first lines identify it.
    s["id"] = hashlib.sha1("\n".join(text[:400]).encode()).hexdigest()[:12]
    return s


def kv(body):
    out = {}
    for part in body.split(", "):
        bits = part.strip().split(" ", 1)
        if len(bits) == 2:
            out[bits[0]] = bits[1]
    return out


def summarize(s):
    w = s["windows"][1:] or s["windows"]  # the first report holds the loading
    frames = sum(sum(x["hist"]) for x in w)
    hist = [sum(x["hist"][i] for x in w) for i in range(7)]
    avg_ms = sum(x["ms"] * sum(x["hist"]) for x in w) / frames if frames else 0
    gpu = s["gpu_ms"][1:] or s["gpu_ms"]
    sc = s["scene"][1:] or s["scene"]
    return {
        "id": s["id"], "pull": s["pull"], "console": s["console"], "build": s.get("build"),
        "firmware": s.get("firmware"), "exefs_version": s.get("exefs_version"),
        "mode": "/".join(s["modes"]) or "handheld (default)",
        "render": s["settings"].get("render"), "upscaling": s["settings"].get("upscaling"),
        "dynamic": s["settings"].get("dynamic"), "dynamic_floor": s["settings"].get("dynamic_floor"),
        "texture_size": s["settings"].get("texture_size"),
        "texcap": ",".join(s["texcap"]) or "none",
        "fps_limit": s["settings"].get("fps_limit"),
        "ram_compression": s["settings"].get("ram_compression"),
        "clocks_boot": s.get("clocks_boot"),
        "frames": frames, "minutes": round(frames * avg_ms / 60000, 1),
        "avg_fps": round(1000 / avg_ms, 2) if avg_ms else None,
        "avg_frame_ms": round(avg_ms, 2),
        "share_on_time": round((hist[0] + hist[1]) / frames, 4) if frames else None,
        "share_over_50ms": round(sum(hist[3:]) / frames, 4) if frames else None,
        "hist": dict(zip(BUCKETS, hist)),
        "gpu_busy_ms": round(sum(gpu) / len(gpu), 2) if gpu else None,
        "scene_min": "x".join(map(str, min((x["min"] for x in sc), default=(0, 0)))) if sc else None,
        "scene_max": "x".join(map(str, max((x["max"] for x in sc), default=(0, 0)))) if sc else None,
        "windows": [{"from": x["from"], "fps": round(1000 / x["ms"], 2), "ms": x["ms"]}
                    for x in s["windows"]],
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("logs")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    seen, rows = set(), []
    for p in sorted(Path(a.logs).glob("*/*/*.log")):
        if p.name not in ("last.log", "prev.log"):
            continue
        s = parse(p)
        if not s or s["id"] in seen or len(s["windows"]) < 2:
            continue
        seen.add(s["id"])
        rows.append(summarize(s))
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    (out / "sessions.json").write_text(json.dumps(rows, indent=1))
    flat = [k for k in rows[0] if k not in ("windows", "hist", "clocks_boot")] if rows else []
    with open(out / "sessions.csv", "w", newline="") as f:
        wr = csv.writer(f)
        wr.writerow(flat + ["cpu_boot", "gpu_boot", "mem_boot"] + BUCKETS)
        for r in rows:
            c = r["clocks_boot"] or {}
            wr.writerow([r[k] for k in flat] + [c.get("cpu"), c.get("gpu"), c.get("mem")] +
                        [r["hist"][b] for b in BUCKETS])
    print(f"{len(rows)} sessions")


if __name__ == "__main__":
    main()
