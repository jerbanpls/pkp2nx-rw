# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Link Play over the home network needs ldn_mitm, a program by spacemeowx2.
PKP2NX does not carry it: the player gets it from its author, and this copies
that file to the card, for the settings app there to install."""
import os
import re
import zipfile

import engine_card
import engine_core as core

PROGRAM = "exefs.nsp"
ITS_PLACE = "4200000000000010/" + PROGRAM  # in the author's zip
LARGEST = 4 << 20  # the settings app takes no larger one
_FIX = ("On the author's page the right file is the one named sdcard. Choose that zip as it is, or "
        "the exefs.nsp in its folder atmosphere/contents/4200000000000010.")


def program_of(path):
    """The program in the player's file: a zip that has it, or the program itself."""
    data = None
    try:
        if zipfile.is_zipfile(path):
            with zipfile.ZipFile(path) as z:
                found = [i for i in z.infolist() if ("/" + i.filename).endswith("/" + ITS_PLACE)]
                if len(found) == 1 and found[0].file_size <= LARGEST:
                    data = z.read(found[0])
        elif os.path.getsize(path) <= LARGEST:
            with open(path, "rb") as f:
                data = f.read()
    except (zipfile.BadZipFile, EOFError, OSError, NotImplementedError, RuntimeError, ValueError) as e:
        raise core.Failure("bad_link_play", "%s could not be read." % os.path.basename(path), _FIX) from e
    if data is None or len(data) < 1024 or not data.startswith(b"PFS0"):
        raise core.Failure("bad_link_play", "%s has no ldn_mitm in it." % os.path.basename(path), _FIX)
    return data


def cmd_link_play(args, via):
    core.usage(args, 1, "usage: link-play <file>")
    data = program_of(args[0])
    stem = os.path.splitext(os.path.basename(args[0]))[0]
    stem = re.sub(r"[^A-Za-z0-9._() -]", "_", stem).strip(". ")[:60] or "ldn_mitm"

    def send(sd, card):
        number, name = 1, stem + ".nsp"
        while True:
            target = "%s/ldn_mitm/%s" % (sd.ROOT, name)
            there = card.read(target)
            if there == data:
                break
            if there is None:
                card.put_bytes(data, target)  # compared in full there
                break
            number += 1
            name = "%s (%d).nsp" % (stem, number)
        sd.push_settings_app(card)  # an old one has no Link Play Support
        return {"sent": name}

    return engine_card.with_card(via, send)
