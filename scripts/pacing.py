#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""A table of the frame pacing reports in runtime logs, to compare two runs.

Every log named on the command line gets a table of its own. With --from FRAME
the windows that end before that frame are left out.

The runtime sums up every 600 frames; each such window is a row. "-" stands
where the log has nothing. Times are ms a frame unless something else is said.

  ms, 34+        between presents; frames that took 34 ms or longer
  30fps, 20fps   presents that waited for two, three screen refreshes
  GPU, gap       GPU at work; GPU idle between two frames
  win            wait for a window texture
  fence          the game's other waits for the GPU
  path           what is left of ms: the CPU's side
  fa, early, settle   gpu_frame_ahead on or off; frame fences it answered early
                 and calls that waited for the GPU first (both a frame)
  restor, relief unpacking compressed memory; pauses when memory ran short
  GPU clock      the least and the most ms from a present to the GPU's end
  lock spin      lock_spin on or off; checking on all threads
  core 3         fourth_core shared on or off

With gpu_frame_ahead or lock_spin set to alternate, or fourth_core to
shared_alternate, a log compares with itself. They change at different
frames, so take rows that differ in one of them only.
"""
import re
import sys

NUM = r"([\d.]+)"
WINDOW = re.compile(r"frame pacing: frames (\d+)-(\d+): " + NUM + " ms between presents on average; " +
                    ", ".join(span + r" (\d+)" for span in (
                        "under 20 ms", "20-34", "34-50", "50-67", "67-100", "100-200",
                        "200 or more")))

# The other lines of a report, and which columns their numbers fill. "waits",
# "least", "most", "checking" and "spin" are no columns: see with_sums().
REPORTS = [(re.compile(text), columns) for text, columns in (
    (r"presents shown for 1 refresh: \d+, for 2: (\d+), for 3: (\d+)", ("30fps", "20fps")),
    (r"frame pacing: GPU busy " + NUM + r" ms a frame \(", ("GPU",)),
    (NUM + " from a frame's end to the next one's first submit", ("gap",)),
    (r"the game's threads waited [\d.]+ ms a frame for service calls and " + NUM +
     " ms for the GPU or the screen", ("waits",)),
    ("included there: " + NUM + " ms a frame until a window texture was free", ("win",)),
    (NUM + r" waits a frame for its fence ended ahead of the GPU \(sync \d+\), " + NUM +
     r" service\s+calls a frame let the GPU catch up.*?this was (on|off) in these frames",
     ("early", "settle", "fa")),
    (r"GPU clock: on the CPU's clock the GPU ended a frame (-?[\d.]+) to (-?[\d.]+) ms after "
     "its present", ("least", "most")),
    (NUM + " ms a frame checking on all threads; it was (on|off) in these frames",
     ("checking", "spin")),
    ("frame pacing: shared core 3: it was (on|off) in these frames", ("core 3",)),
    (r"chunks unpacked \(" + NUM + r" ms a frame\), (\d+) pauses because memory had run out",
     ("restor", "relief")))]

TABLE = (("frames", -13), ("ms", 6), ("34+", 5), ("30fps", 5), ("20fps", 5), ("GPU", 6), ("gap", 6),
         ("win", 6), ("fence", 6), ("path", 6), ("fa", 4), ("early", 6), ("settle", 6),
         ("restor", 6), ("relief", 6), ("GPU clock", 15), ("lock spin", 9), ("core 3", 7))


def windows(path):
    """The windows of a log, each a dict of what the log says about it."""
    out = []
    with open(path, errors="replace") as log:
        for line in log:
            head = WINDOW.search(line)
            if head:
                first, last, ms, _, _, *slow = head.groups()
                out.append({"frames": "%s-%s" % (int(first), int(last)), "last": int(last),
                            "ms": ms, "34+": sum(map(int, slow))})
            elif out:
                for form, columns in REPORTS:
                    # The first line of a kind counts.
                    found = columns[0] not in out[-1] and form.search(line)
                    if found:
                        out[-1].update(zip(columns, found.groups()))
    return out


def with_sums(window):
    """The window with the columns that more than one number makes."""
    w = dict(window)
    if "waits" in w and "win" in w:
        fence = float(w["waits"]) - float(w["win"])
        w["fence"] = "%.1f" % fence
        w["path"] = "%.1f" % (float(w["ms"]) - float(w["win"]) - fence)
    if "least" in w:
        w["GPU clock"] = "%(least)s..%(most)s" % w
    if "spin" in w:
        w["lock spin"] = "%(spin)s %(checking)s" % w
    return w


def print_table(path, since):
    print(path)
    form = " ".join("%%%ds" % width for _, width in TABLE)
    print(form % tuple(name for name, _ in TABLE))
    for window in windows(path):
        if window["last"] >= since:
            cells = with_sums(window)
            print(form % tuple(cells.get(name, "-") for name, _ in TABLE))


def main(argv):
    words, since = list(argv[1:]), 1
    while "--from" in words[:-1]:
        i = words.index("--from")
        since = int(words[i + 1])
        del words[i:i + 2]
    if not words:
        print("usage: python3 -I scripts/pacing.py [--from FRAME] <log> [...]", file=sys.stderr)
        return 2
    for path in words:
        print_table(path, since)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
