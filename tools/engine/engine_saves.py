# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Save backups: the zips on the console's card, and copies of them on this
computer.

On the card they are in the saves folder of PKP2NX, where the settings app
writes and restores them, and in JKSV's folders for the game. No copy writes
over a backup: a name that is taken by another one gets a number. Only
save-delete and save-delete-here delete one, the one that is named. The save
itself is only in the console, so only the settings app there can back it up or
put one back; save-ask leaves it a request on the card."""
import contextlib
import errno
import hashlib
import os
import re
import shutil
import threading
import time
import zipfile

import engine_card
import engine_core as core

JKSV = "/JKSV"
GAME = "pokopia"  # the game whose saves these are, as JKSV names its folder
NEEDED = ("G00/CMNDAT.BIN", "S00/SYDAT.BIN")
_WHEN = re.compile(r"(\d{4})-(\d\d)-(\d\d)[ _](\d\d)-(\d\d)(?:-(\d\d))?")
# In the saves folder, both known to the settings app: a request for a backup, and
# the note of a restore that is not finished yet.
ASKED = "backup-wanted.txt"
RESTORING = ("restore-unfinished.txt", "restore-unfinished.txt.new")
_SPARE = 64 << 20  # room left on a full drive
FULL = (errno.ENOSPC, errno.EDQUOT)


def _with_card(via, work_on):
    """with_card, and a full drive of this computer told in plain words."""
    try:
        return engine_card.with_card(via, work_on)
    except OSError as e:
        if e.errno not in FULL:
            raise
        raise core.Failure("no_room", "This PC's drive is full.",
                           "Make room, then try again. The backups on the console are unchanged.")


# --- one backup -------------------------------------------------------------------------

def check_backup(path):
    """Fails unless the file is a whole zip with a Pokopia save in it."""
    bad = None
    try:
        with zipfile.ZipFile(path) as z:
            names = ["/" + name for name in z.namelist()]
            if z.testzip() is not None:
                bad = "is damaged"
            elif not all(any(n.endswith("/" + want) for n in names) for want in NEEDED):
                bad = "has no Pokopia save in it"
    except (zipfile.BadZipFile, EOFError, OSError, NotImplementedError, RuntimeError, ValueError) as e:
        if isinstance(e, OSError) and e.errno:
            raise
        bad = "is damaged"
    if bad:
        raise core.Failure("bad_backup", "The backup %s %s." % (os.path.basename(path), bad),
                           "Nothing was changed. Use another backup.")


def usable(name):
    return name.lower().endswith(".zip") and not name.startswith(".") and \
        not re.search(r'[\\/:*?"<>|\x00-\x1f]', name)


def made_at(name, otherwise=0):
    """When a backup was made: its name says it, on this computer's clock."""
    found = None
    for found in _WHEN.finditer(name):
        pass  # the last one: a player's name may look like a date too
    if found:
        with contextlib.suppress(ValueError, OverflowError):
            return time.mktime((*(int(n or 0) for n in found.groups()), 0, 0, -1))
    return otherwise


def _hash(path):
    sha = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            sha.update(block)
    return sha.hexdigest()


# --- on this computer ---------------------------------------------------------------------

def _local(folder):
    rows = []
    if os.path.isdir(folder):
        for name in os.listdir(folder):
            path = os.path.join(folder, name)
            if usable(name) and os.path.isfile(path):
                rows.append({"name": name, "bytes": os.path.getsize(path),
                             "time": made_at(name, os.path.getmtime(path))})
    return sorted(rows, key=lambda row: (-row["time"], row["name"]))


def _tidy(folder):
    """A copy that was stopped leaves its half file: no backup, so it goes."""
    for name in os.listdir(folder):
        if name.endswith(".part") and usable(name[:-len(".part")]):
            with contextlib.suppress(OSError):
                os.remove(os.path.join(folder, name))


def cmd_saves_here(args):
    core.usage(args, 1, "usage: saves-here <folder>")
    return {"dir": args[0], "here": _local(args[0])}


def _keep(part, folder, name):
    """Gives a checked file its name; the name it got, and whether it is new."""
    stem, end = os.path.splitext(name)
    number, ours = 1, None
    while True:
        target = os.path.join(folder, name)
        if not os.path.exists(target):
            os.rename(part, target)
            return name, True
        if os.path.getsize(target) == os.path.getsize(part):
            ours = ours or _hash(part)
            if _hash(target) == ours:
                os.remove(part)
                return name, False
        number += 1
        name = "%s (%d)%s" % (stem, number, end)


# --- on the card ----------------------------------------------------------------------------

def _places(sd, card):
    yield "app", sd.ROOT + "/saves"
    for game in card.list(JKSV):
        game = engine_card.posixpath_base(game)
        if GAME in game.lower():
            yield "jksv", "%s/%s" % (JKSV, game)


def _on_card(sd, card):
    rows = []
    for place, folder in _places(sd, card):
        for name in map(engine_card.posixpath_base, card.list(folder)):
            size = card.size("%s/%s" % (folder, name)) if usable(name) else None
            if size:
                rows.append({"name": name, "bytes": size, "time": made_at(name), "place": place,
                             "path": "%s/%s" % (folder, name)})
    return sorted(rows, key=lambda row: (-row["time"], row["name"]))


def _local_copy(row, names):
    """The name that a backup on the card has here, "" when it is not here.
    names: those of the files here of its size. When its own name was taken,
    _keep gave it a number."""
    if row["name"] in names:
        return row["name"]
    stem, end = map(re.escape, os.path.splitext(row["name"]))
    return min((n for n in names if re.fullmatch(r"%s \(\d+\)%s" % (stem, end), n)),
               key=lambda n: (len(n), n), default="")


def _listed(sd, card, folder):
    here = _local(folder)
    sizes = {}
    for row in here:
        sizes.setdefault(row["bytes"], []).append(row["name"])
    there = _on_card(sd, card)
    for row in there:
        row["local"] = _local_copy(row, sizes.get(row["bytes"], []))
        row["kept"] = bool(row["local"])
    known = {(row["local"], row["bytes"]) for row in there}
    for row in here:
        row["on_card"] = (row["name"], row["bytes"]) in known
    asked = card.size("%s/saves/%s" % (sd.ROOT, ASKED)) is not None
    return {"dir": folder, "card": there, "here": here, "asked": asked}


def cmd_saves(args, via):
    core.usage(args, 1, "usage: saves <folder>")
    return _with_card(via, lambda sd, card: _listed(sd, card, args[0]))


@contextlib.contextmanager
def _telling(part, name, done, total):
    """Tells twice a second how far the copy to the file part is: over Wi-Fi a
    large backup takes minutes, and no kind of card connection says it itself."""
    def tell():
        here = 0
        with contextlib.suppress(OSError):  # not there yet
            here = os.path.getsize(part)
        core.progress("card", done + here, total, "bytes", "Copying " + name)

    def watch():
        while not over.wait(0.5):
            tell()

    over = threading.Event()
    watcher = threading.Thread(target=watch, daemon=True)
    tell()
    watcher.start()
    try:
        yield
    finally:
        over.set()
        watcher.join()


def _fetch(card, row, folder, done, total):
    part = os.path.join(folder, row["name"] + ".part")
    try:
        with _telling(part, row["name"], done, total):
            card.steady(lambda: card.get(row["path"], part))
        if os.path.getsize(part) != row["bytes"]:
            raise core.Failure("short_copy", "The copy of %s is not complete." % row["name"],
                               "The backup on the console is unchanged. Try again.")
        check_backup(part)
        with open(part, "rb+") as f:
            os.fsync(f.fileno())
        return _keep(part, folder, row["name"])
    finally:
        with contextlib.suppress(FileNotFoundError):
            os.remove(part)


def cmd_save_get(args, via):
    """Copies backups from the card to a folder here: the ones named by their
    card path, or every one that is not here yet. A damaged one is told of at
    the end and does not hold the others back; named alone, it is a failure."""
    if not args:
        raise core.Failure("usage", "usage: save-get <folder> [<card path> ...]")
    folder, wanted = args[0], args[1:]

    def fetch(sd, card):
        rows = _listed(sd, card, folder)["card"]
        todo = [r for r in rows if (r["path"] in wanted if wanted else not r["kept"])]
        if len(todo) < len(set(wanted)):
            raise core.Failure("gone", "That backup is not on the console any more.",
                               "Read the list again.")
        os.makedirs(folder, exist_ok=True)
        _tidy(folder)
        total, done = sum(r["bytes"] for r in todo), 0
        if shutil.disk_usage(folder).free < total + _SPARE:
            raise core.Failure("no_room", "This PC does not have enough free space for the backups.",
                               "Make room, then try again. Nothing was changed.")
        got, bad = [], []
        for row in todo:
            try:
                name, new = _fetch(card, row, folder, done, total)
                got += [name] if new else []
            except core.Failure as e:
                if e.code != "bad_backup" or len(wanted) == 1:
                    raise
                core.emit("log", level="warn", text=e.text)
                bad.append(row["name"])
            done += row["bytes"]
        return {**_listed(sd, card, folder), "copied": got, "damaged": bad}

    return _with_card(via, fetch)


def cmd_save_put(args, via):
    """Copies a backup file of this computer to the card, for the settings app
    there to restore. It becomes no part of the save by that."""
    core.usage(args, 2, "usage: save-put <folder> <backup file>")
    folder, path = args
    name = os.path.basename(path)
    if not usable(name) or not os.path.isfile(path):
        raise core.Failure("bad_backup", "%s is not a backup file (.zip)." % name,
                           "Choose a .zip that has a Pokopia save in it.")
    check_backup(path)

    def send(sd, card):
        stem, end = os.path.splitext(name)[0], ".zip"  # the app there wants small letters
        number, target = 1, "%s/saves/%s%s" % (sd.ROOT, stem, end)
        size = os.path.getsize(path)
        while card.size(target) is not None and not card.same(path, 0, size, target, True):
            number += 1
            target = "%s/saves/%s (%d)%s" % (sd.ROOT, stem, number, end)
        card.put(path, target, full=True)
        return {**_listed(sd, card, folder), "sent": engine_card.posixpath_base(target)}

    return _with_card(via, send)


# --- deleting, and asking for one ---------------------------------------------------------------

def _delete_here(folder, name):
    path = os.path.join(folder, name)
    if not usable(name) or not os.path.isfile(path):
        raise core.Failure("gone", "That backup is not on this PC any more.", "Read the list again.")
    try:
        os.remove(path)
    except OSError as e:
        raise core.Failure("not_deleted", "%s could not be deleted (%s)." % (name, e.strerror),
                           "Close other programs that use the file, then try again.")


def _restores_it(sd, card, path):
    """Whether a restore that was cut off still needs this backup."""
    for note in RESTORING:
        text = card.read("%s/saves/%s" % (sd.ROOT, note)) or b""
        if any(line.endswith(path.encode()) for line in text.splitlines()):
            return True
    return False


def cmd_save_delete_here(args):
    core.usage(args, 2, "usage: save-delete-here <folder> <name>")
    folder, name = args
    _delete_here(folder, name)
    return {"dir": folder, "here": _local(folder), "deleted": name}


def cmd_save_delete(args, via):
    """Deletes one backup from the card, and with a third argument the copy of
    that name here, too. The one here goes last: if the card fails, it stays."""
    if len(args) not in (2, 3):
        raise core.Failure("usage", "usage: save-delete <folder> <card path> [<name here>]")
    folder, path = args[:2]

    def delete(sd, card):
        if path not in [row["path"] for row in _on_card(sd, card)]:
            raise core.Failure("gone", "That backup is not on the console any more.",
                               "Read the list again.")
        if _restores_it(sd, card, path):
            raise core.Failure("in_use", "A restore that was cut off still needs this backup.",
                               "Open Saves in PKP2NX on the Switch and finish it first.")
        with sd.o2n_card.may_change(path):  # it can be in JKSV's folder
            card.steady(lambda: card.remove(path))
        if card.exists(path):
            raise core.Failure("not_deleted", "The console did not delete the backup.",
                               "Close other apps that use the card, then try again.")
        for name in args[2:]:
            _delete_here(folder, name)
        return {**_listed(sd, card, folder), "deleted": engine_card.posixpath_base(path)}

    return _with_card(via, delete)


def cmd_save_ask(args, via):
    """Asks the settings app for a backup of the save in use: it makes one when
    it is opened next. "no" takes the request back."""
    if len(args) not in (1, 2) or args[1:] not in ([], ["no"]):
        raise core.Failure("usage", "usage: save-ask <folder> [no]")

    def ask(sd, card):
        note = "%s/saves/%s" % (sd.ROOT, ASKED)
        if args[1:]:
            card.steady(lambda: card.remove(note))
        else:
            card.put_bytes(b"The PC app asks for a backup of the save.\n", note)
        return _listed(sd, card, args[0])

    return _with_card(via, ask)
