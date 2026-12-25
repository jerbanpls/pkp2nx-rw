# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The shaders in Camelot's CRA archives (the format itself: ../o2n_cra.py)."""
import struct
import sys

import o2n_cra
from shaderfind import blob
from shaderfind.codec import zstd_decompress


def _problem(out, what, where, error):
    out.skipped["CRA %s not read: %s" % (what, str(error).split(": ", 1)[-1])] += 1
    print("o2n_shextract: %s: %s" % (where, error), file=sys.stderr)


def _member(data, label, out):
    """A file or a NARC member: unpacked, and its own members each the same
    way if it is a NARC."""
    try:
        data = o2n_cra.undo(data, zstd_decompress)
        if data[:4] == b"NARC":
            for number, member in enumerate(o2n_cra.narc_members(data, label)):
                _member(member, "%s/%d" % (label, number), out)
            return
    except Exception as e:  # also what zlib, zstd and LZ4 raise
        _problem(out, "member", label, e)
        return
    blob.scan(data, label, out)


def files(path, label, entries, out):
    """Some of the archive's files. Sound streams and movies are told by their
    first block, as unscrambling is what takes the time."""
    with open(path, "rb") as f:
        for entry in entries:
            if entry.first_block(f)[:4] in o2n_cra.SKIP_HEADS:
                continue
            where = "%s#%s" % (label, entry.path)
            try:
                data = entry.data(f)
            except o2n_cra.Error as e:
                _problem(out, "file", where, e)
                continue
            _member(data, where, out)


def jobs(path, label, modules, parts=64):
    """The archive's files split into runs of about equal size, as jobs
    (path, label, ("cra", entries), size); None when no module holds its file
    table."""
    for module in modules:
        try:
            entries = o2n_cra.Index(module).files()
            break
        except (o2n_cra.Error, ValueError, IndexError, struct.error):  # as o2n_movies.py
            continue
    else:
        return None
    target = sum(entry.size for entry in entries) / parts
    made, run, size = [], [], 0

    def close():
        name = "%s[%d-%d]" % (label, run[0].index, run[-1].index)
        made.append((path, name, ("cra", tuple(run)), size))

    for entry in entries:
        run.append(entry)
        size += entry.size
        if size >= target:
            close()
            run, size = [], 0
    if run:
        close()
    return made
