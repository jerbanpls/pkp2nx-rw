# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""results.tsv, failed.txt and summary.txt."""
import collections
import json
import os
import re

from o2n_shb_second import REASONS


def failure_class(message):
    """A message without its numbers, keys and quoted names, to count alike
    failures together."""
    message = re.sub(r"0x[0-9a-fA-F]+|\b[0-9a-f]{16}\b|\b\d+\b", "N", message)
    return re.sub(r"'[^']*'", "'X'", message)[:160]


def ok_detail(job, seconds, note, retried, picked):
    """The detail column of a shader that built."""
    key = job["key"]
    parts = ["uam %.1f s" % seconds]
    if note:
        parts.append(note)
    if job.get("swap_of"):
        parts.append("replaces %s (shader_swap)" % job["swap_of"])
    if key in retried:
        parts.append("textureSize types %s" % json.dumps(job.get("sampler_types")))
    if job.get("image_formats"):
        parts.append("image formats %s" % json.dumps(job["image_formats"]))
    if job.get("layer_clamp"):
        parts.append("layer clamp %s" % json.dumps(job["layer_clamp"]))
    if key in picked:
        parts.append("second version: %s" % picked[key])
    return "; ".join(parts)


class Report:
    def __init__(self):
        self.by_stage = collections.defaultdict(collections.Counter)
        self.translate_classes = collections.Counter()
        self.uam_classes = collections.Counter()
        self.no_precise = []
        self.total = self.ok = 0

    def row(self, job, comp, fails, retried, picked):
        """(result, detail) of one job, counted."""
        key, stage = job["key"], job["stage"]
        if key in fails:
            result, detail = "translate_failed", "%s @ %s" % fails[key]
            self.translate_classes[stage, failure_class(fails[key][0])] += 1
        else:
            status, error, seconds, note = comp[key]
            if status == 0:
                result, detail = "ok", ok_detail(job, seconds, note, retried, picked)
                if note:
                    self.no_precise.append(key)
            else:
                detail = next((t for t in error.splitlines() if "rror" in t), error[:200])
                result = "uam_failed"
                self.uam_classes[stage, failure_class(detail)] += 1
        self.by_stage[stage][result] += 1
        self.total += 1
        self.ok += result == "ok"
        return result, detail.replace("\t", " ").replace("\n", " ")

    def summary(self, opts, unknown, picked, image_notes):
        lines = []
        if unknown:
            lines.append("listed keys not in the extraction: %d" % len(unknown))
        for stage in sorted(self.by_stage):
            count = self.by_stage[stage]
            lines.append("%s: %d, ok %d, translation failed %d, uam failed %d" % (
                stage, sum(count.values()), count["ok"], count["translate_failed"],
                count["uam_failed"]))
        lines.append("all: %d, ok %d, failed %d (failed.txt)" % (
            self.total, self.ok, self.total - self.ok))
        if opts.second:
            why = collections.Counter(picked.values())
            differ, built = opts.second_stats
            listed = ", ".join("%s %d" % (reason, why[reason]) for reason in REASONS)
            lines.append("second version (without the predicated block step): %d of %d shaders "
                         "differ; taken for %d (%s)" % (differ, built, len(picked), listed))
        if self.no_precise:
            lines.append("compiled without 'precise' after a uam crash or timeout: %d (%s)" % (
                len(self.no_precise), " ".join(self.no_precise[:20])))
        if image_notes:
            lines.append("image formats:")
            lines.extend("  " + note for note in image_notes)
        for title, classes in (("translation failures:", self.translate_classes),
                               ("uam failures:", self.uam_classes)):
            if classes:
                lines.append(title)
                lines.extend("  %5d %s %s" % (n, stage, text)
                             for (stage, text), n in classes.most_common(40))
        return lines


def write_reports(opts, jobs, comp, fails, retried, picked, unknown, image_notes):
    """Writes the three files, prints the summary; True if all built."""
    report = Report()
    with open(os.path.join(opts.work, "results.tsv"), "w") as every, \
            open(os.path.join(opts.work, "failed.txt"), "w") as failed:
        every.write("key\tstage\tresult\tdetail\n")
        for job in jobs:
            result, detail = report.row(job, comp, fails, retried, picked)
            text = "\t".join((job["key"], job["stage"], result, detail)) + "\n"
            every.write(text)
            if result != "ok":
                failed.write(text)
    lines = report.summary(opts, unknown, picked, image_notes)
    with open(os.path.join(opts.work, "summary.txt"), "w") as out:
        out.write("\n".join(lines) + "\n")
    print("\n".join(lines), flush=True)
    return report.ok == report.total
