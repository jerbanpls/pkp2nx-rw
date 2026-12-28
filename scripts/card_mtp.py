# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The SD card over USB (MTP) on Linux, through gio, the file tool of GLib;
gvfs-mtp does the USB part. Any other gio URI works the same way.

MTP moves whole files only. So a quick check compares sizes, a full check
reads the file back into a temporary file, and a part of a big file is cut
out into a temporary file before it goes."""
import contextlib
import os
import posixpath
import shutil
import subprocess

from card_core import (ROOT_NEW, ROOT_OLD, Card, CardError, cut_out, digest, without_folder,
                       work_folder)

SPARE = 256 << 20  # what a temporary file must leave free
# How gio's complaint ends when there is nothing at a place.
NOT_THERE = (": No such file or directory", ": File not found")


class WholeFileWay(Card):
    """What the ways over MTP share. They set tmpdir."""

    checks = ("size", "sha256")
    compares = False

    def room(self, size, purpose):
        """Stops when the temporary folder cannot take `size` bytes."""
        free = shutil.disk_usage(self.tmpdir).free
        if free < size + SPARE:
            raise CardError("%.1f GiB free in %s, %.1f GiB needed for %s; give --tmp DIR on a "
                            "drive with room" % (free / 2**30, self.tmpdir, size / 2**30, purpose))

    def holds(self, local, base, size, path, full):
        if not full:
            return True  # the caller compared the sizes
        self.room(size, "reading %s back" % posixpath.basename(path))
        with work_folder("o2n-readback-", self.tmpdir) as tmp:
            copy = os.path.join(tmp, "file")
            self.get(path, copy)
            with open(local, "rb") as ours, open(copy, "rb") as theirs:
                return digest(ours, base, size) == digest(theirs, 0, os.path.getsize(copy))


ANSWER_S = 120  # a console that has not answered a short question by then is stuck


def gio(*args, check=True):
    """Runs `gio args`. The finished process; with check a failure raises.
    LANGUAGE: its messages are not to be translated (NOT_THERE)."""
    limit = None if args[0] == "copy" else ANSWER_S  # a large file takes as long as it takes
    try:
        done = subprocess.run(["gio", *args], capture_output=True, text=True,
                              env={**os.environ, "LANGUAGE": "C"}, timeout=limit)
    except subprocess.TimeoutExpired as e:
        raise CardError("the console did not answer over USB for %d seconds. Unplug the cable, "
                        "open the USB file transfer (MTP) app again, and try again"
                        % ANSWER_S) from e
    except OSError as e:
        raise CardError("USB copies need the program gio, which does not start (%s)" % e) from e
    if check and done.returncode:
        raise CardError("gio %s: %s" % (" ".join(args), complaint(done)))
    return done


def works(*args):
    """Whether gio does this without an error."""
    return gio(*args, check=False).returncode == 0


def complaint(done):
    return (done.stderr or done.stdout).strip()


def pick_storage(storages, has):
    """Which of these storage URIs is the console's SD card: the first with
    PKP2NX's folder under either name, else the only one with a switch
    folder (a card that PKP2NX was never on). None when that is not clear.
    has(uri): whether something is there."""
    for uri in storages:
        if has(uri + ROOT_NEW) or has(uri + ROOT_OLD):
            return uri
    homebrew = [uri for uri in storages if has(uri + "/switch")]
    return homebrew[0] if len(homebrew) == 1 else None


def mtp_devices():
    """The URIs of the MTP devices gio knows, each mounted now."""
    waiting, mounted = set(), []
    for line in gio("mount", "-li").stdout.splitlines():
        if "activation_root=mtp://" in line:
            waiting.add(line.split("activation_root=")[1].strip())
        elif line.lstrip().startswith("Mount(") and "mtp://" in line:
            mounted.append(line.split("->")[1].strip())
    for uri in sorted(waiting):
        if not any(m.startswith(uri) for m in mounted):
            gio("mount", uri, check=False)
    # One device can stand in both lists.
    return list(dict.fromkeys(uri.rstrip("/") + "/" for uri in sorted(waiting) + mounted))


def mtp_card():
    """The URI of the console's SD card among the MTP devices."""
    storages = []
    for device in mtp_devices():
        for name in gio("list", device, check=False).stdout.split("\n"):
            if name.strip() and device + name.strip() not in storages:
                storages.append(device + name.strip())
    if not storages:
        raise CardError("no console found over USB. Connect it, and open the USB file transfer "
                        "(MTP) app on it")
    found = pick_storage(storages, lambda uri: works("info", uri))
    if not found:
        raise CardError("no SD card with switch/pkp2nx, and not exactly one with a switch "
                        "folder. Found: %s. Unplug the other devices, or name the card with "
                        "--via mtp://..." % ", ".join(storages))
    return found


class GioWay(WholeFileWay):
    FOLDER = "standard::type: 2"  # as gio info prints a folder's type

    def __init__(self, uri, tmpdir):
        self.uri = uri.rstrip("/")
        self.tmpdir = tmpdir
        self.made = set()  # URIs of folders known to be there
        self.label = "USB (%s)" % self.uri if uri.startswith("mtp://") else self.uri

    def at(self, path):
        return "%s/%s" % (self.uri, path.strip("/"))

    def own(self, path):
        return self.at(self.owned(path))

    # Reading. "Could not look" must not pass for "nothing there": what is on
    # the card would be written anew.
    def absent(self, path, done):
        """Whether nothing is at path, after a gio that failed there. The part
        of gio that talks to the console may answer in another language: then
        the folder above tells."""
        if complaint(done).endswith(NOT_THERE):
            return True
        folder, name = posixpath.split(path.rstrip("/"))
        if not name:
            return False
        above = gio("list", "-h", self.at(folder), check=False)
        if above.returncode:
            return self.absent(folder, above)
        return name not in map(str.strip, above.stdout.splitlines())

    @staticmethod
    def unsure(path, done):
        return CardError("could not tell over USB what is at %s (%s). Reconnect the cable, then "
                         "try again" % (path, complaint(done) or "no size"))

    def about(self, path):
        """What gio says of a path; None when nothing is there."""
        done = gio("info", "-a", "standard::size,standard::type", self.at(path), check=False)
        if not done.returncode:
            return done
        if self.absent(path, done):
            return None
        raise self.unsure(path, done)

    def list(self, path):
        done = gio("list", self.at(path), check=False)
        if done.returncode:
            if self.is_dir(path):
                raise self.unsure(path, done)
            return []
        return sorted(filter(None, map(str.strip, done.stdout.splitlines())))

    def exists(self, path):
        return self.about(path) is not None

    def is_dir(self, path):
        done = self.about(path)
        return done is not None and self.FOLDER in done.stdout

    def size(self, path):
        done = self.about(path)
        if done is None or self.FOLDER in done.stdout:
            return None
        for line in done.stdout.splitlines():
            if line.strip().startswith("standard::size:"):
                return int(line.rsplit(":", 1)[1])
        raise self.unsure(path, done)

    def get(self, path, local):
        done = gio("copy", self.at(path), local, check=False)
        if done.returncode:
            raise CardError("reading %s failed: %s" % (path, complaint(done)))

    # Writing.
    def part_of(self, path):
        # gio rename takes a name such as -1954451011.bin for an option, and
        # knows no "--" before it; gio move does not work over MTP. A file with
        # such a name is written in its place and checked there.
        return path if posixpath.basename(path)[:1] == "-" else super().part_of(path)

    def mkdirs(self, path):
        uri = self.own(path)
        if uri in self.made:
            return
        done = gio("mkdir", "-p", uri, check=False)
        if done.returncode and not works("info", uri):  # it also fails for a folder that is there
            raise CardError("gio mkdir -p %s: %s" % (uri, complaint(done)))
        self.made.add(uri)

    def send(self, local, base, size, part, progress):
        self.remove(part)
        if base == 0 and size == os.path.getsize(local):
            self.upload(local, part)
            progress(size)
            return
        self.room(size, "a part of %s" % posixpath.basename(part))
        with work_folder("o2n-part-", self.tmpdir) as tmp:
            piece = os.path.join(tmp, "part")
            cut_out(local, base, size, piece)
            self.upload(piece, part)
        progress(size)

    def upload(self, local, part):
        done = gio("copy", local, self.own(part), check=False)
        if done.returncode:
            with contextlib.suppress(CardError):
                self.remove(part)
            raise CardError("%s did not get to the card: %s (run it again; finished files are "
                            "skipped)" % (part, complaint(done)))

    def rename(self, src, dst):
        gio("rename", self.own(src), posixpath.basename(dst))
        self.made = without_folder(self.made, self.at(src))

    def remove(self, path):
        # gio remove also takes an empty folder.
        return not self.is_dir(path) and works("remove", self.own(path))

    def rmdir(self, path):
        if not self.is_dir(path) or self.list(path) or not works("remove", self.own(path)):
            return False
        self.made = without_folder(self.made, self.at(path))
        return True
