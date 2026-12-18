#!/usr/bin/env python3
"""Host-side LSFG-02 parser and deterministic pacing/overload replay tests."""
import importlib.util
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location(
    "lsfg_timing_report", ROOT / "tools/lsfg_timing_report.py"
)
report_mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report_mod)


def simulate_pacing(intervals_us: list[int], fg_cost_us: list[int],
                    cache_ok: bool = True, ts_valid: bool = True):
    """Deterministic mirror of 30 FPS game pacing + bounded FG overload policy."""
    if not cache_ok:
        return {"mode": "off_cache_reject", "real": len(intervals_us), "gen": 0, "skip": 0, "misses": 0}
    real = gen = skip = misses = consecutive_misses = 0
    fallback = False
    healthy_since = 0
    history = []
    for dt, fg in zip(intervals_us, fg_cost_us):
        real += 1
        if dt >= 100_000:
            history.clear()
        if fallback:
            healthy_since += 1
            if healthy_since >= 60:
                fallback = False
                consecutive_misses = 0
            continue
        predicted_late = (fg > 15_670) or (not ts_valid and dt > 34_000)
        if predicted_late:
            skip += 1
            history.append(1)
            if sum(history[-10:]) >= 3:
                fallback = True
                healthy_since = 0
                consecutive_misses += 1
        else:
            gen += 1
            history.append(0)
            if dt + fg > 34_000:
                misses += 1
    return {"mode": "fallback" if fallback else "active", "real": real, "gen": gen, "skip": skip, "misses": misses}


class Lsfg02Tests(unittest.TestCase):
    def test_parser_r4_r5_and_duplicates(self):
        with tempfile.TemporaryDirectory() as td:
            r4 = Path(td) / "r4.log"
            r4.write_text(
                "I PKP2NX PKP1.0.1 runtime, based on Ounce2NX (build da2e555700000001)\n"
                "I NVN: 600 frames in 20000 ms (30.00 fps): 580 under 34 ms, 2 at 50 ms or more\n"
                "I NVN: 8138 frames in 282667 ms (28.79 fps): 7134 under 34 ms, 80 at 50 ms or more\n"
                "I Game ran and stopped: normal\n"
            )
            r5 = Path(td) / "r5.log"
            r5.write_text(
                "I PKP2NX PKP1.0.1 runtime, based on Ounce2NX (build 8462ad03be944108)\n"
                "I NVN: frame gen: ready for 1280x720 (flow 320x180)\n"
                "I NVN: 600 frames in 20000 ms (30.00 fps): 580 under 34 ms, 2 at 50 ms or more\n"
                "I NVN: 7200 frames in 259272 ms (27.77 fps): 4561 under 34 ms, 108 at 50 ms or more\n"
                "I NVN: frame gen: 13.50 ms (600 frames; 7800 generated frames so far)\n"
                "I Game ran and stopped: normal\n"
            )
            p4 = report_mod.parse_log(r4)
            p5 = report_mod.parse_log(r5)
            self.assertFalse(p4["fg_ready"])
            self.assertTrue(p5["fg_ready"])
            self.assertGreaterEqual(p5["generated_frames_max"], 7800)
            self.assertGreater(p5["post_warmup"]["frames"], 7000)
            self.assertAlmostEqual(p5["post_warmup"]["fps"], 27.77, delta=0.1)
            self.assertEqual(len(report_mod.check_duplicates([p5, p5])), 1)

    def test_parser_diag_and_partial(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "diag.log"
            p.write_text(
                "I PKP2NX PKP1.0.1 runtime, based on Ounce2NX (build 32903911b116afe9)\n"
                "I NVN: frame gen: ready for 1280x720 (flow 320x180)\n"
                "I NVN: 600 frames in 20000 ms (30.00 fps): 590 under 34 ms, 0 at 50 ms or more\n"
                "I NVN: 600 frames in 20000 ms (30.00 fps): 595 under 34 ms, 1 at 50 ms or more\n"
                "I NVN: frame gen diag: real=600 pairs=590 gen=590 skip=10 miss_ts=2 "
                "fg_gpu_us=4200000 slice_wait_us=180000 acq2_us=950000 pres_gen_us=300000 pres_real_us=310000\n"
            )
            res = report_mod.parse_log(p)
            self.assertEqual(res["build_id"], "32903911b116afe9")
            self.assertEqual(res["post_warmup"]["frames"], 600)
            self.assertEqual(len(res["diag_blocks"]), 1)
            self.assertEqual(res["diag_blocks"][0]["pairs"], 590)
            self.assertIn("partial_or_unclean_exit", res["issues"])

    def test_parser_frame_pacing_blocks(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "pacing.log"
            p.write_text(
                "I PKP2NX PKP1.0.1 runtime, based on Ounce2NX (build 37eb4dd6753f4e26)\n"
                "I frame pacing: frames 1-600: 65.1 ms between presents on average; "
                "under 20 ms 1, 20-34 465, 34-50 34, 50-67 10, 67-100 20, 100-200 30, 200 or more 40\n"
                "I frame pacing: frames 601-1200: 33.3 ms between presents on average; "
                "under 20 ms 0, 20-34 570, 34-50 28, 50-67 2, 67-100 0, 100-200 0, 200 or more 0\n"
                "I Game ran and stopped: normal\n"
            )
            res = report_mod.parse_log(p)
            self.assertEqual(res["total_frames"], 1200)
            self.assertEqual(res["post_warmup"]["frames"], 600)
            self.assertAlmostEqual(res["post_warmup"]["fps"], 30.03, delta=0.05)
            self.assertAlmostEqual(res["post_warmup"]["under34_pct"], 95.0, delta=0.01)
            self.assertAlmostEqual(res["post_warmup"]["over50_pct"], 0.33, delta=0.01)
            self.assertEqual(res["issues"], [])

    def test_deterministic_replays(self):
        steady30 = simulate_pacing([33_333] * 120, [8_000] * 120)
        self.assertEqual(steady30["gen"], 120)
        self.assertEqual(steady30["skip"], 0)

        overload = simulate_pacing([33_333] * 30, [20_000] * 30)
        self.assertEqual(overload["mode"], "fallback")
        self.assertGreater(overload["skip"], 0)

        recovered = simulate_pacing([33_333] * 5 + [33_333] * 65, [20_000] * 5 + [7_000] * 65)
        self.assertEqual(recovered["mode"], "active")

        rejected = simulate_pacing([33_333] * 60, [8_000] * 60, cache_ok=False)
        self.assertEqual(rejected["mode"], "off_cache_reject")
        self.assertEqual(rejected["gen"], 0)

        missing_ts = simulate_pacing([35_000] * 10, [0] * 10, ts_valid=False)
        self.assertEqual(missing_ts["mode"], "fallback")


if __name__ == "__main__":
    unittest.main()
