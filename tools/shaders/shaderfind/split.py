# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Cutting one large archive's entries into jobs of similar weight."""


def cut(weights, parts):
    """[(range of entries, their weight)]: each run is closed when it reaches
    a parts-th of the total (rounded up)."""
    target = max(1, (sum(weights) + parts - 1) // parts)
    runs, start, weight = [], 0, 0
    for end, more in enumerate(weights, 1):
        weight += more
        if weight >= target:
            runs.append((range(start, end), weight))
            start, weight = end, 0
    if start < len(weights):
        runs.append((range(start, len(weights)), weight))
    return runs
