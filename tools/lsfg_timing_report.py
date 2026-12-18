#!/usr/bin/env python3
"""Parse PKP2NX runtime logs for LSFG-02 timing and duplicate/partial evidence checks."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

BUILD_RE = re.compile(r"PKP2NX .*?runtime.*?\(build ([0-9a-f]{16})\)")
BLOCK_RE = re.compile(
    r"NVN: (\d+) frames in (\d+) ms .*?(\d+) under 34 ms, (\d+) at 50 ms or more"
)
PACING_RE = re.compile(
    r"frame pacing: frames (\d+)-(\d+): ([\d.]+) ms between presents on average; "
    r"under 20 ms (\d+), 20-34 (\d+), 34-50 (\d+), 50-67 (\d+), 67-100 (\d+), 100-200 (\d+), 200 or more (\d+)"
)
FG_READY_RE = re.compile(r"NVN: frame gen: ready for (\d+x\d+)")
FG_COUNT_RE = re.compile(r"\((\d+) frames; (\d+) generated frames so far\)")
DIAG_RE = re.compile(
    r"NVN: frame gen diag: real=(\d+) pairs=(\d+) gen=(\d+) skip=(\d+) "
    r"miss_ts=(\d+) fg_gpu_us=(\d+) slice_wait_us=(\d+) acq2_us=(\d+) "
    r"pres_gen_us=(\d+) pres_real_us=(\d+)"
)


def parse_log(path: Path) -> dict:
    text = path.read_text(errors="replace")
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    build_m = BUILD_RE.search(text)
    build_id = build_m.group(1) if build_m else None
    fg_ready = bool(FG_READY_RE.search(text))

    blocks = []
    cum_frames = 0
    for m in BLOCK_RE.finditer(text):
        frames = int(m.group(1))
        ms = int(m.group(2))
        under34 = int(m.group(3))
        over50 = int(m.group(4))
        start_f = cum_frames
        cum_frames += frames
        blocks.append(
            dict(
                start=start_f,
                end=cum_frames,
                frames=frames,
                ms=ms,
                under34=under34,
                over50=over50,
            )
        )

    if not blocks:
        for m in PACING_RE.finditer(text):
            start_f = int(m.group(1)) - 1
            end_f = int(m.group(2))
            avg_ms = float(m.group(3))
            bins = [int(x) for x in m.groups()[3:]]
            frames = sum(bins)
            cum_frames += frames
            blocks.append(
                dict(
                    start=start_f,
                    end=end_f,
                    frames=frames,
                    ms=round(avg_ms * frames),
                    under34=bins[0] + bins[1],
                    over50=sum(bins[3:]),
                )
            )

    post_warmup = [b for b in blocks if b["start"] >= 600]
    pw_frames = sum(b["frames"] for b in post_warmup)
    pw_ms = sum(b["ms"] for b in post_warmup)
    pw_u34 = sum(b["under34"] for b in post_warmup)
    pw_o50 = sum(b["over50"] for b in post_warmup)

    fg_counts = [int(m.group(2)) for m in FG_COUNT_RE.finditer(text)]
    diag_blocks = []
    for m in DIAG_RE.finditer(text):
        keys = (
            "real", "pairs", "gen", "skip", "miss_ts",
            "fg_gpu_us", "slice_wait_us", "acq2_us", "pres_gen_us", "pres_real_us",
        )
        diag_blocks.append({k: int(v) for k, v in zip(keys, m.groups())})

    issues = []
    if not build_id:
        issues.append("missing_build_id")
    if not blocks:
        issues.append("missing_timing_blocks")
    elif pw_frames == 0:
        issues.append("no_post_warmup_frames")
    if "Game ran and stopped" not in text and "final report" not in text:
        issues.append("partial_or_unclean_exit")

    return {
        "path": str(path),
        "sha256": digest,
        "build_id": build_id,
        "fg_ready": fg_ready,
        "total_frames": cum_frames,
        "generated_frames_max": max(fg_counts) if fg_counts else 0,
        "post_warmup": {
            "frames": pw_frames,
            "ms": pw_ms,
            "fps": round(pw_frames * 1000.0 / pw_ms, 2) if pw_ms else 0.0,
            "under34_pct": round(pw_u34 * 100.0 / pw_frames, 2) if pw_frames else 0.0,
            "over50_pct": round(pw_o50 * 100.0 / pw_frames, 2) if pw_frames else 0.0,
        },
        "diag_blocks": diag_blocks,
        "issues": issues,
    }


def check_duplicates(reports: list[dict]) -> list[tuple[str, str, str]]:
    dups = []
    seen_sha = {}
    seen_sig = {}
    for r in reports:
        sha = r["sha256"]
        sig = (r["build_id"], r["total_frames"], r["post_warmup"]["ms"])
        if sha in seen_sha:
            dups.append((r["path"], seen_sha[sha], "identical_file"))
        elif r["total_frames"] > 0 and sig in seen_sig:
            dups.append((r["path"], seen_sig[sig], "identical_counts"))
        else:
            seen_sha[sha] = r["path"]
            seen_sig[sig] = r["path"]
    return dups


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("logs", nargs="+", type=Path)
    ap.add_argument("--reject-duplicates", action="store_true")
    args = ap.parse_args()
    reports = [parse_log(p) for p in args.logs]
    dups = check_duplicates(reports)
    print(json.dumps({"reports": reports, "duplicates": dups}, indent=2))
    if args.reject_duplicates and dups:
        sys.exit(2)


if __name__ == "__main__":
    main()
