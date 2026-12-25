# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""What the parts of scripts/sdftp.py share: stopping with a message, options
of a command line, a game's profile, and names on the card."""
import os
import re
import sys

import o2n_profile

# In a game's folder on the card. The runtime looks for the same names
# (include/o2n/config.h, nvn_pack.h, romfs.h).
PACK_NAME = "shaders.pack"
PACK_PART_FMT = "shaders.%d.pack"
PACK_PARTS = 8  # with the first
PACK_FIX_NAME = "shaders.fix.pack"
SBUF_NAME = "shaders.sbuf"
GSFOLD_NAME = "shaders.gsfold"
WARM_NAME = "shaders-warm.txt"
MOVIES_NAME = "movies.pack"
MODULE_DIR = "modules"
DRAWDUMP_NAME = "drawdump.txt"
ROMFS_PACK_SUFFIX = ".o2n-pack"  # a RomFS folder in packed form (include/o2n/romfs.h)
EXPECT_SUFFIX = ".o2n-expect"  # what the RomFS folder should hold, for the launcher
RECEIPT_SUFFIX = ".install.ini"  # beside a copied title (include/o2n/config.h)
PARKED = ".off"  # ending of an update's folder that is not the chosen one


def die(why):
    """Ends the run. The desktop app shows the last line of stderr."""
    sys.stderr.write("sdftp: %s\n" % why)
    raise SystemExit(1)


def take_flag(args, flag):
    """(args without the flag, whether it was there)."""
    rest = [a for a in args if a != flag]
    return rest, len(rest) < len(args)


def take_value(args, option):
    """(args without `option VALUE`, VALUE or None)."""
    if option not in args:
        return args, None
    before, after = args[:args.index(option)], args[args.index(option) + 1:]
    if not after:
        die("%s needs a value" % option)
    return before + after[1:], after[0]


def plain(value):
    """A profile value without its ' #' comment and spare spaces at the ends."""
    return value.split(" #", 1)[0].strip()


def profile_rows(path):
    """The profile's lines in reading order: [(where, key, value as written)].
    `where` is for messages."""
    try:
        found = o2n_profile.lines(path)
    except o2n_profile.ProfileError as e:
        die(str(e))
    rows = []
    for where, line in found:
        key, _, value = line.partition("=")
        rows.append((where, key.strip(), value))
    return rows


def read_profile(path):
    """The profile as {key: value}, the last line of a key counting, with the
    numbers title_id and version, and local_ini: the file for the paths of
    this computer."""
    prof = {key: plain(value) for _, key, value in profile_rows(path)}
    missing = [k for k in ("name", "folder", "title_id") if not prof.get(k)]
    if missing:
        die("profile %s has no %s" % (path, missing[0]))
    if not re.fullmatch(r"[\w.-]{1,64}", prof["folder"], re.ASCII):
        die("folder must be 1 to 64 letters, digits, dots, dashes or _, not %r" % prof["folder"])
    prof["local_ini"] = o2n_profile.where_local(path)
    prof["title_id"] = int(prof["title_id"], 0)
    prof["version"] = int(prof.get("version") or "0", 0)
    return prof


def local_path(prof, key):
    """A path of this computer that a command cannot do without."""
    path = prof.get(key)
    if not path:
        die("the profile has no %s; add a line '%s = <path>' to %s" %
            (key, key, prof["local_ini"]))
    return path


def beside_exefs(prof, name):
    """A folder of the dump next to its exefs, such as romfs."""
    return os.path.join(os.path.dirname(os.path.normpath(local_path(prof, "exefs"))), name)


def game_folder(card, prof):
    return "%s/games/%s" % (card.home, prof["folder"])
