# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The console's SD card for the PC tools: open_card(via) gives it, whatever
the way there is.

  ftp (or nothing)   the console's FTP app; address in O2N_FTP_HOST,
                     O2N_FTP_PORT, O2N_FTP_USER and O2N_FTP_PASS (.env)
  usb (or mtp)       the console's USB file transfer app: gio on Linux,
                     external/bin/o2n-mtp.exe on Windows
  mtp://, file://    a place gio can reach (Linux)
  anything else      the folder where the card itself is mounted

What the card can do, and the safe order of a copy: Card in card_core.py. This
module holds what all ways share for one run: PKP2NX's folder on this card
(ROOT) and the rule that nothing is written outside it.
"""
import os
import posixpath
import subprocess  # noqa: F401 (the tests replace subprocess.run through this module)
import tempfile
from contextvars import ContextVar

import card_folder
import card_ftp
import card_mtp
import card_winmtp
from card_core import (RESCUE_APP, RESCUE_DIR, ROOT_NEW, ROOT_OLD,  # noqa: F401
                       CardError, Progress)
from card_mtp import mtp_card
from card_winmtp import win_mtp_helper  # noqa: F401 (tools/engine)

ROOT = ROOT_NEW   # set by use_root when a card is opened
ROOT_USERS = []   # functions that get ROOT too, for modules with a copy of it

_rescue_goes = ContextVar("rescue_goes", default=False)  # see put_rescue


def pick_root(exists):
    """PKP2NX's folder on a card, by the console's own rule (o2n_sd_pick in
    include/o2n/sdroot.h). Only the console renames the old folder: until
    then it stays in use, also beside a new one that holds no games yet."""
    if exists(ROOT_NEW) and exists(ROOT_NEW + "/games"):
        return ROOT_NEW
    return ROOT_OLD if exists(ROOT_OLD) else ROOT_NEW


def use_root(card):
    """Makes this card's folder the one that is used from now on."""
    global ROOT
    ROOT = getattr(card, "root_hint", None) or pick_root(card.exists)
    for tell in ROOT_USERS:
        tell(ROOT)
    return ROOT


def owned(path):
    """The path in its plain form when it may be written, else CardError."""
    path = posixpath.normpath(path)
    allowed = (path + "/").startswith(ROOT + "/")
    if not allowed and _rescue_goes.get():
        allowed = path in (RESCUE_DIR, RESCUE_APP, RESCUE_APP + ".part")
    if not allowed:
        raise CardError("refusing to write outside %s: %s" % (ROOT, path))
    return path


def put_rescue(card, local):
    """Copies the Rescue app, which has a folder of its own on the card so
    that it works when PKP2NX's folder does not. The one copy that may write
    there."""
    before = _rescue_goes.set(True)
    try:
        card.put(local, RESCUE_APP, full=True)
        if not card.same(local, 0, os.path.getsize(local), RESCUE_APP, True):
            raise CardError("Rescue failed final verification")
    finally:
        _rescue_goes.reset(before)


class _Here:
    """Ties a way to this module (see Card in card_core.py). Looked up at each
    call: ROOT changes with the card, and the desktop app has a Progress of
    its own."""

    @property
    def home(self):
        return ROOT

    def owned(self, path):
        return owned(path)

    def progress(self, *what):
        return Progress(*what)


class FtpCard(_Here, card_ftp.FtpWay):
    pass


class LocalCard(_Here, card_folder.FolderWay):
    pass


class GioCard(_Here, card_mtp.GioWay):
    pass


class WinMtpCard(_Here, card_winmtp.WindowsWay):
    pass


def open_card(via, tmpdir=None, *, repo=None):
    """The card that `via` names, its folder chosen (use_root). tmpdir: for
    whole-file copies over USB. repo: the checkout whose tools are used."""
    via = (via or "ftp").strip()
    if not tmpdir:
        tmpdir = tempfile.gettempdir()
    if via == "ftp":
        card = FtpCard(card_ftp.connect_from_env)
    elif via not in ("usb", "mtp"):
        card = GioCard(via, tmpdir) if "://" in via else LocalCard(via)
    elif os.name == "nt":
        card = WinMtpCard(tmpdir, repo)
    else:
        card = GioCard(mtp_card(), tmpdir)
    try:
        use_root(card)
    except BaseException:
        card.close()
        raise
    return card
