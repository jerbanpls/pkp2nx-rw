# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The safe copy that every way to the console's SD card shares.

A way (card_ftp.py, card_folder.py, card_mtp.py, card_winmtp.py) knows how to
reach the card; Card, here, knows in which order a file may change on it:

  1. The same bytes are there already: nothing is sent.
  2. The new bytes go to <name>.part. <name> itself is not touched.
  3. The .part is compared with the file on this computer.
  4. Only a good .part takes the place of <name>; a bad one is removed.

So a copy that stops at any point leaves the old file, or a whole new one
under one of the two names. Paths are the card's own, from its root.
scripts/o2n_card.py makes the finished classes from a way and the folder that
may be written.
"""
import contextlib
import hashlib
import os
import posixpath
import shutil
import tempfile
import time

# PKP2NX's folder on the card, and its name before PKP1.2.
ROOT_NEW = "/switch/pkp2nx"
ROOT_OLD = "/switch/ounce2nx"
RESCUE_DIR = "/switch/PKP2NX-Rescue"
RESCUE_APP = RESCUE_DIR + "/PKP2NX-Rescue.nro"

MIB = 1 << 20
PAUSES = (2, 5, 10, 20)  # seconds before each new connection
BROKE = ("the connection to the console broke. Check that it is awake and has a good connection, "
         "then copy again: it goes on where it stopped")
FULL = "the SD card is full. Make room on it, then copy again: what is done already stays done"
# Files that the console saves by way of <name>.new and finishes after a cut
# (include/o2n/wholefile.h).
SWAPPED = ("settings.ini", "mods.ini")
SAMPLES = 8  # a quick check reads this many ranges of 1 MiB


class CardError(Exception):
    """The card cannot do what was asked; the text is for the player."""


class CardLost(CardError):
    """The connection to the card broke, or none could be opened."""


def remove_left(where, prefix):
    """The work folders of steps that were ended from outside, once a day has passed: a part of the
    game in one takes gigabytes."""
    with contextlib.suppress(OSError), os.scandir(where) as entries:
        for entry in entries:
            with contextlib.suppress(OSError):
                if (entry.name.startswith(prefix) and entry.is_dir(follow_symlinks=False)
                        and time.time() - entry.stat(follow_symlinks=False).st_mtime > 24 * 3600):
                    shutil.rmtree(entry.path, ignore_errors=True)


@contextlib.contextmanager
def work_folder(prefix, where=None):
    """A folder on this computer for the time of one step (in `where`, else the
    system's place for such folders)."""
    folder = tempfile.mkdtemp(prefix=prefix, dir=where)
    remove_left(os.path.dirname(folder), prefix)
    try:
        yield folder
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def digest(f, start, length):
    """SHA-256 of `length` bytes of the open file f from `start` (fewer when
    the file ends before)."""
    sha = hashlib.sha256()
    f.seek(start)
    while length > 0:
        block = f.read(min(MIB, length))
        if not block:
            break
        sha.update(block)
        length -= len(block)
    return sha.hexdigest()


def ranges_to_check(size, full):
    """[(offset, length)] that a check compares: all of a small file or of a
    full check, else SAMPLES ranges spread from the first byte to the end."""
    if full or size <= SAMPLES * MIB:
        return [(0, size)]
    stride = (size - MIB) // (SAMPLES - 1)
    return [(i * stride, MIB) for i in range(SAMPLES)]


def cut_out(source, start, length, target, moved=None):
    """Writes `length` bytes of the file `source` from `start` to a new file
    `target` and waits until they are on the disk. moved(n) after each block."""
    with open(source, "rb") as src, open(target, "wb") as out:
        src.seek(start)
        while length > 0:
            block = src.read(min(4 * MIB, length))
            if not block:
                raise CardError("%s ended early" % source)
            out.write(block)
            length -= len(block)
            if moved:
                moved(len(block))
        out.flush()
        os.fsync(out.fileno())


def without_folder(made, folder):
    """The set of folders known to be on the card, less `folder` and what was
    in it: it was renamed or removed, and must be made again when needed."""
    folder = folder.rstrip("/")
    inside = folder + "/"
    return {m for m in made if not (m == folder or m.startswith(inside))}


WAITING = "waiting for the console. Is its USB app still open?"


class Progress:
    """Called with the number of bytes that just went; prints how far the
    copy is, at most once in 30 seconds. `skip` is what an earlier copy had
    sent already."""

    EVERY = 30

    def __init__(self, name, size, done_before, total):
        self.name = name
        self.size = size
        self.before = done_before
        self.total = total
        self.sent = self.skip = 0
        self.began = self.spoke = time.time()

    def __call__(self, n):
        self.sent += n
        now = time.time()
        if now - self.spoke < self.EVERY:
            return
        self.spoke = now
        speed = self.sent / 1e6 / max(now - self.began, 1e-3)
        here = self.skip + self.sent
        overall = self.before + here
        minutes = (self.total - overall) / 1e6 / max(speed, 1e-3) / 60
        print("    %s: %.0f/%.0f MB, %.1f MB/s, all files %.1f/%.1f GB, ~%d min left" % (
            self.name, here / 1e6, self.size / 1e6, speed, overall / 1e9, self.total / 1e9,
            minutes), flush=True)

    def quiet(self):
        """The console has taken nothing for a while."""
        print("    %s: %s" % (self.name, WAITING), flush=True)


class Card:
    """A card, whatever the way. A way supplies:

      list(path)            names in a folder, sorted; [] without the folder
      exists(path), is_dir(path)     is_dir is False for a link to a folder
      size(path)            of a file; None for a folder or nothing
      get(path, local)      copies a file to this computer
      remove(path)          True when a file went; False for a folder
      rmdir(path)           True when an empty folder went
      mkdirs(path), rename(old, new)
      send(local, start, size, part, progress)
                            that range of a file into `part`; returns how many
                            bytes were there from an earlier copy
      holds(local, start, size, path, full)
                            whether `path`, known to have that size, has the
                            same bytes (full: every one compared)

    scripts/o2n_card.py supplies home (PKP2NX's folder), owned(path), which
    raises CardError for a path that may not be written, and
    progress(name, size, done_before, total)."""

    label = ""
    verb = "copied"
    pack_waits = None  # why the last copy left the card's shader pack (sdftp_game.py)
    checks = ("size + sampled sha256", "sha256")  # what a quick and a full check are called

    def locked(self):
        """Whether the card is known to take no files."""
        return False

    def gone(self):
        """Whether the card is known to be away."""
        return False

    def reconnect(self):
        """Opens a lost connection again."""

    def lost(self, error):
        """Whether an error means that the connection broke."""
        return isinstance(error, CardLost)

    def no_room(self, error):
        """Whether an error of a copy to the card means that the card has no room."""
        return False

    def refusal(self, error):
        """A sentence for an error with which the card refused a step; None for
        another error."""
        return None

    def steady(self, step):
        """step(), and again on a new connection each time that one breaks: a
        console's Wi-Fi drops out for some seconds now and then."""
        broke = False
        for pause in (*PAUSES, None):
            try:
                if broke:
                    self.reconnect()
                return step()
            except Exception as e:
                if not self.lost(e):
                    raise
                if pause is None:
                    raise CardLost(BROKE) from e
                print("  connection problem (%s); connecting again" % (str(e) or type(e).__name__),
                      flush=True)
            broke = True
            time.sleep(pause)
        return None

    def close(self):
        """Ends the connection."""

    def part_of(self, path):
        """The name a file has while it is copied."""
        return path + ".part"

    def beside(self, path):
        """Every name a copy of the file may leave next to it when it is cut."""
        return (path + ".part",)

    def whole(self, path):
        """Where the file is that belongs at path: under <path>.new when a save
        or a copy of a file of SWAPPED was cut before its last step."""
        fresh = path + ".new"
        if posixpath.basename(path) in SWAPPED and self.size(path) is None and \
                self.size(fresh) is not None:
            return fresh
        return path

    def promote(self, src, dst):
        """Puts src in the place of dst. By default dst goes first, since not
        every way renames over a file; src is a checked, whole copy by then. A
        file of SWAPPED waits under the name where the console looks for it."""
        if self.size(dst) is not None:
            if posixpath.basename(dst) in SWAPPED:
                fresh = dst + ".new"
                if self.size(fresh) is not None:
                    self.remove(fresh)
                self.rename(src, fresh)
                src = fresh
            self.remove(dst)
        self.rename(src, dst)

    compares = True  # whether holds() can look at every byte without a copy of the file

    def same(self, local, base, size, path, full):
        """Whether path holds that range of the local file already."""
        return self.size(path) == size and self.holds(local, base, size, path, full)

    def put(self, local, path, full=False, base=0, size=None, done_before=0, total=None,
            quiet=False, remade=False):
        """Copies a local file (or `size` bytes of it from `base`) to path in
        the safe order above, and goes on with it when the connection breaks.
        full: checks every byte. remade: known to be another file than the one
        copied before, which a look at some of its bytes may miss. done_before and total: the bytes of the larger
        copy this file belongs to. Returns the size. On a full card the half
        file goes again: the game needs some room for its save."""
        try:
            return self.steady(lambda: self._put(local, path, full, base, size, done_before, total,
                                                 quiet, remade))
        except Exception as e:
            if not self.no_room(e):
                why = self.refusal(e)
                if why:
                    raise CardError("%s: %s" % (path, why)) from e
                raise
            with contextlib.suppress(Exception):
                self.remove(self.part_of(path))
            raise CardError(FULL) from e

    def _put(self, local, path, full, base, size, done_before, total, quiet, remade):
        path = self.owned(path)
        if size is None:
            size = os.path.getsize(local) - base
        found = self.whole(path)
        if found != path:
            self.rename(found, path)

        folder, name = posixpath.split(path)
        if name.isdigit():  # a part of a file too large for the card: shown as that file
            name = posixpath.basename(folder)

        def progress():
            return self.progress(name, size, done_before,
                                 size if total is None else total)

        there = self.size(path) == size
        if remade and there and self.compares:
            print("  checking %s" % path, flush=True)
        if there and (self.compares or not remade) and \
                self.holds(local, base, size, path, full or remade):
            progress()(size)  # a file that needs no copy still moves the bar
            if not quiet:
                print("  same     %s" % path, flush=True)
            return size

        self.mkdirs(posixpath.dirname(path))
        part = self.part_of(path)
        began = time.time()
        resumed = self.send(local, base, size, part, progress()) or 0
        # What was there of a half file may be of the one before.
        whole = self.same(local, base, size, part, full or bool(remade and resumed))
        if not whole and resumed:  # it went on with the half of another file
            self.remove(part)
            resumed = self.send(local, base, size, part, progress()) or 0
            whole = self.same(local, base, size, part, full)
        took = max(time.time() - began, 1e-3)
        if not whole:
            self.remove(part)
            raise CardError("%s: verification failed. The damaged copy was removed from the card. "
                            "Copy again" % path)
        if part != path:
            self.promote(part, path)
        print("  %-8s %s (%d bytes%s, %.1f MB/s, %s ok)" % (
            self.verb, path, size, ", resumed at %d" % resumed if resumed else "",
            (size - resumed) / 1e6 / took, self.checks[bool(full)]), flush=True)
        return size

    def put_bytes(self, data, path):
        """Copies a few bytes made by the caller to path, checked in full."""
        with work_folder("o2n-card-") as tmp:
            local = os.path.join(tmp, "data")
            with open(local, "wb") as f:
                f.write(data)
            self.put(local, path, full=True)

    def read(self, path):
        """The bytes of a small file, or None when there is none."""
        if self.size(path) is None:
            return None
        with work_folder("o2n-card-") as tmp:
            local = os.path.join(tmp, "file")
            self.get(path, local)
            with open(local, "rb") as f:
                return f.read()

    def remove_tree(self, path, done=None):
        """Removes a file, or a folder with everything in it. A link goes
        itself, never what it points to. What is not there is no error; what
        does not go is. done(path) after each file and folder."""
        path = self.owned(path)
        folder = self.is_dir(path)
        if folder:
            for name in self.list(path):
                if "/" not in name and name not in (".", ".."):
                    self.remove_tree("%s/%s" % (path, name), done)
        if (self.rmdir if folder else self.remove)(path):
            if done:
                done(path)
        elif self.exists(path):
            raise CardError(("cannot delete the folder %s" if folder else "cannot delete %s") % path)
