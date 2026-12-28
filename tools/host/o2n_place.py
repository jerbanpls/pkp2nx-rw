# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""How a finished file takes the place of the one before."""
import os
import sys
import time

SCANNER_DONE_IN = 30  # seconds


def put_in_place(part, path):
    """os.replace(), with patience on Windows: it refuses while any program has
    one of the two open, as a virus scanner has a new file for some seconds."""
    until = None
    while True:
        try:
            return os.replace(part, path)
        except PermissionError:
            if os.name != "nt":
                raise
            if until is None:
                until = time.monotonic() + SCANNER_DONE_IN
                print("another program has %s open: waiting up to %d seconds"
                      % (os.path.basename(path), SCANNER_DONE_IN), file=sys.stderr, flush=True)
            elif time.monotonic() > until:
                raise
        time.sleep(0.1)
