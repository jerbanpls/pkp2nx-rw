# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The SD card in a card reader: a folder of this computer (card_core.py)."""
import errno
import ntpath
import os
import posixpath
import re
import shutil
import tempfile

from card_core import RESCUE_APP, RESCUE_DIR, Card, CardError, cut_out, digest, ranges_to_check


def card_folder(text):
    """The folder a player typed for the card, with links followed."""
    folder = os.path.expanduser(text)
    if os.name == "nt":
        # "E:" alone means the drive's current folder, not its top.
        if re.fullmatch("[A-Za-z]:", folder):
            folder += "\\"
        elif ntpath.splitdrive(folder)[0] and not ntpath.isabs(folder):
            raise CardError("use an absolute drive path for the card: %s" % folder)
    folder = os.path.realpath(folder)
    if not os.path.isdir(folder):
        raise CardError("%s is not a folder (the card's root, mounted)" % folder)
    return folder


def usable_name(name):
    """Whether a part of a card path is a plain name on this system."""
    if name in (".", "..") or any(c in name for c in "\\:\0"):
        return False
    return os.name != "nt" or not name.endswith((" ", "."))


def lies_in(folder, path):
    try:
        shared = os.path.commonpath([folder, path])
    except ValueError:  # on another drive
        return False
    return os.path.normcase(shared) == os.path.normcase(folder)


class FolderWay(Card):
    def __init__(self, root):
        self.root = card_folder(root)
        self.label = "the card at %s" % self.root

    def fence(self, path):
        """The folder that the real place of this card path must be in: the
        whole card for reading the console's own folders, PKP2NX's folder
        for a path in it, so no link there leads a copy elsewhere."""
        plain = posixpath.normpath(path)
        if os.name == "nt":
            plain = plain.lower()
        if plain.lower() in [p.lower() for p in (RESCUE_DIR, RESCUE_APP, RESCUE_APP + ".part")]:
            return RESCUE_DIR
        return self.home if (plain + "/").startswith(self.home + "/") else "/"

    def at(self, path):
        """Where a card path is on this computer; CardError for one that is
        no card path or that a link takes out of its fence."""
        names = path.strip("/").split("/") if path != "/" else []
        if path[:1] != "/" or path[:2] == "//" or not all(map(usable_name, names)):
            raise CardError("invalid card path: %s" % path)
        place = os.path.join(self.root, *names)
        fence = self.fence(path)
        if fence == RESCUE_DIR and os.path.islink(place):
            raise CardError("Unexpected link in Rescue path")
        limit = os.path.join(self.root, *fence.strip("/").split("/")) if fence != "/" else self.root
        if not lies_in(limit, os.path.realpath(place)):
            raise CardError("card path leaves %s: %s" % (limit, path))
        return place

    def own(self, path):
        """at() for a path that is about to change."""
        return self.at(self.owned(path))

    # Reading.
    def exists(self, path):
        return os.path.exists(self.at(path))

    def is_dir(self, path):
        place = self.at(path)
        return os.path.isdir(place) and not os.path.islink(place)

    def size(self, path):
        place = self.at(path)
        if os.path.isfile(place):
            return os.path.getsize(place)
        return None

    def list(self, path):
        try:
            names = os.listdir(self.at(path))
        except OSError:
            names = []
        return sorted(names)

    def get(self, path, local):
        shutil.copyfile(self.at(path), local)

    def holds(self, local, base, size, path, full):
        with open(local, "rb") as ours, open(self.at(path), "rb") as theirs:
            for start, length in ranges_to_check(size, full):
                if digest(ours, base + start, length) != digest(theirs, start, length):
                    return False
        return True

    # Writing.
    def mkdirs(self, path):
        os.makedirs(self.own(path), exist_ok=True)

    def locked(self):
        try:
            with tempfile.TemporaryFile(prefix="o2n-", dir=self.root):
                return False
        except OSError as error:
            return error.errno in (errno.EROFS, errno.EACCES, errno.EPERM)

    def gone(self):
        return not os.path.isdir(self.root)

    def refusal(self, error):
        named = isinstance(error, OSError) and isinstance(error.filename, str) and \
            lies_in(self.root, os.path.realpath(error.filename))
        if not named:
            return None  # a file of this computer
        return "the SD card did not take or give a file (%s). Is it still connected, and not " \
               "locked?" % (error.strerror or type(error).__name__)

    def no_room(self, error):
        return isinstance(error, OSError) and error.errno in (errno.ENOSPC, errno.EDQUOT)

    def send(self, local, base, size, part, progress):
        # Said before a long copy, not at its end. A half file there makes way for this one.
        # total 0: a device that does not say its size.
        drive = shutil.disk_usage(self.root)
        if drive.total and drive.free + (self.size(part) or 0) < size:
            raise OSError(errno.ENOSPC, os.strerror(errno.ENOSPC))
        cut_out(local, base, size, self.own(part), progress)

    def rename(self, src, dst):
        os.replace(self.own(src), self.own(dst))

    def promote(self, src, dst):
        self.rename(src, dst)  # replaces dst in one step

    def remove(self, path):
        place = self.own(path)
        try:
            os.remove(place)
        except (FileNotFoundError, IsADirectoryError, PermissionError):
            return False  # macOS answers "not permitted" for a folder
        return True

    def rmdir(self, path):
        place = self.own(path)
        try:
            os.rmdir(place)
        except OSError:
            return False
        return True
