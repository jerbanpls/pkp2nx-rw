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
(ROOT) and the rule that nothing is written outside it but what may_change names.
"""
import contextlib
import os
import posixpath
import subprocess  # noqa: F401 (the tests replace subprocess.run through this module)
import tempfile
from contextvars import ContextVar

import card_folder
import card_ftp
import card_mtp
import card_winmtp
from card_core import (RESCUE_APP, RESCUE_DIR, ROOT_NEW, ROOT_OLD, WAITING,  # noqa: F401
                       CardError, CardLost, Progress)
from card_mtp import mtp_card
from card_winmtp import win_mtp_helper  # noqa: F401 (tools/engine)

ROOT = ROOT_NEW   # set by use_root when a card is opened
ROOT_USERS = []   # functions that get ROOT too, for modules with a copy of it

_also = ContextVar("also", default=())  # see may_change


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
    # Plain first: with a ".." left in it a path could climb out of the root.
    place = posixpath.normpath(path)
    if place == ROOT or place.startswith(ROOT + "/") or place in _also.get():
        return place
    raise CardError("refusing to write outside %s: %s" % (ROOT, place))


@contextlib.contextmanager
def may_change(*paths):
    """Meanwhile exactly these paths outside of PKP2NX's folder may change, too."""
    before = _also.set(paths)
    try:
        yield
    finally:
        _also.reset(before)


def put_rescue(card, local):
    """Copies the Rescue app, which has a folder of its own on the card so
    that it works when PKP2NX's folder does not. The one copy that may write
    there."""
    with may_change(RESCUE_DIR, RESCUE_APP, *card.beside(RESCUE_APP)):
        card.put(local, RESCUE_APP, full=True)
        if not card.same(local, 0, os.path.getsize(local), RESCUE_APP, True):
            raise CardError("Rescue failed final verification")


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


def _reach(way, tmpdir, repo):
    """The card by one of the ways at the top of this file."""
    if way == "ftp":
        return FtpCard(card_ftp.connect_from_env)
    if way in ("usb", "mtp"):
        return WinMtpCard(tmpdir, repo) if os.name == "nt" else GioCard(mtp_card(), tmpdir)
    return GioCard(way, tmpdir) if "://" in way else LocalCard(way)


def open_card(via, tmpdir=None, *, repo=None):
    """The card that `via` names, its folder chosen (use_root). tmpdir: for
    whole-file copies over USB. repo: the checkout whose tools are used."""
    card = _reach((via or "ftp").strip(), tmpdir or tempfile.gettempdir(), repo)
    try:
        use_root(card)
    except BaseException as e:
        card.close()
        if isinstance(e, Exception) and card.lost(e) and not isinstance(e, CardError):
            raise CardLost("the console stopped answering. Check that it is awake and has a good "
                           "connection, then try again.") from e
        raise
    return card
