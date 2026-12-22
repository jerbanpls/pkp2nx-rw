# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The estimate of the time left in a progress line."""
import time


class TimeLeft:
    """Work in parts of known relative cost. After `after` seconds and a
    hundredth of the cost, the rest is priced at the pace so far."""

    def __init__(self, costs, after=60):
        self.after = after
        self.total = float(sum(costs))
        self.spent = 0.0
        self.t0 = time.monotonic()

    def done(self, cost):
        self.spent += cost

    def text(self, now=None):
        """The tail of a progress line, empty while no estimate is fit."""
        elapsed = (time.monotonic() if now is None else now) - self.t0
        early = elapsed < self.after or self.spent < 0.01 * self.total
        if early or self.total <= 0 or self.spent >= self.total:
            return ""
        left = max(self.total - self.spent, 0)
        return ", about %d s left" % round(elapsed * left / self.spent)
