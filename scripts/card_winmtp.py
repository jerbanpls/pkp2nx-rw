# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The SD card over USB (MTP) on Windows, through o2n-mtp.exe (src/mtp).

The helper does one operation per start: `o2n-mtp.exe <operation> <device>
<storage> <path> ...`. It answers with one JSON object a line and ends with
0, with 3 when the thing asked for is not there, or with another number and a
sentence on stderr."""
import json
import os
import posixpath
import subprocess

from card_core import ROOT_NEW, ROOT_OLD, CardError, without_folder
from card_mtp import WholeFileWay

NOT_THERE = 3
ANSWER_IN = 180     # seconds an operation may take, and
SLOWEST = 500_000   # for the bytes of a file, this many a second on top


def win_mtp_helper(repo=None):
    """Where the helper is, in this checkout or in `repo`."""
    if not repo:
        repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    return os.path.join(repo, "external", "bin", "o2n-mtp.exe")


def one_storage(storages):
    """The storage that is the console's SD card: the one with PKP2NX's
    folder, else the one with a switch folder. Two of a kind: the player has
    to choose, by taking the other away."""
    for mark, folder in ("has_root", ROOT_NEW), ("has_switch", "/switch"):
        fits = [s for s in storages if s.get(mark)]
        if len(fits) == 1:
            return fits[0]
        if fits:
            raise CardError("multiple USB (MTP) storages have %s; disconnect the other "
                            "devices or storages and try again" % folder)
    raise CardError("no USB (MTP) storage has %s or /switch. On a new card, create the "
                    "switch folder or copy once over FTP." % ROOT_NEW)


def folder_of(storage):
    """PKP2NX's folder on that storage. A helper from before PKP1.2 names no
    "root"; the folder it looks for has the old name."""
    named = {"pkp2nx": ROOT_NEW, "ounce2nx": ROOT_OLD}.get(storage.get("root"))
    return named or (ROOT_OLD if storage.get("has_root") else ROOT_NEW)


class WindowsWay(WholeFileWay):
    def __init__(self, tmpdir, repo=None):
        self.tmpdir = tmpdir
        self.helper = win_mtp_helper(repo)
        if not os.path.isfile(self.helper):
            raise CardError("Windows USB transfer needs %s. Install the Windows toolkit or "
                            "run ./scripts/build-mtp.sh in MSYS2 UCRT64." % self.helper)
        self.reconnect()

    def ask(self, operation, *args, absent_ok=False, size=0):
        """The helper's answer, a list of dicts; None for "not there" with
        absent_ok. size: the bytes that move, for how long it may take. A
        console that sleeps answers no more, and Windows does not say so."""
        def failed(why):
            return CardError("Windows MTP %s: %s" % (operation, why))
        try:
            done = subprocess.run([self.helper, operation, *args], stdin=subprocess.DEVNULL,
                                  capture_output=True, encoding="utf-8",
                                  timeout=ANSWER_IN + size / SLOWEST,
                                  creationflags=subprocess.CREATE_NO_WINDOW)
        except subprocess.TimeoutExpired as e:
            raise failed("the console stopped answering. Wake it, open its USB file transfer app "
                         "again and reconnect the cable, then try again: finished files are "
                         "skipped") from e
        except (OSError, UnicodeError) as e:
            raise failed(e) from e
        if done.returncode == NOT_THERE and absent_ok:
            return None
        if done.returncode:
            raise failed(done.stderr.strip() or "helper exited %s" % done.returncode)
        answer = []
        try:
            for line in filter(str.strip, done.stdout.split("\n")):
                answer.append(json.loads(line))
                if not isinstance(answer[-1], dict):
                    raise ValueError("expected a JSON object on each line")
        except ValueError as e:
            raise CardError("invalid Windows MTP %s response: %s" % (operation, e)) from e
        return answer

    def ask_about(self, operation, path, *args, **options):
        return self.ask(operation, self.device, self.storage, path.strip("/"), *args, **options)

    def reconnect(self):
        """Looks for the console again; it may have another storage number."""
        storages = self.ask("storages")
        if not storages:
            raise CardError("no MTP device with storage found over USB: start the console's USB "
                            "file transfer app and connect the cable")
        card = one_storage(storages)
        self.device, self.storage = card["device_id"], card["storage_id"]
        self.label = "USB (%s / %s)" % (card["device_name"] or self.device,
                                        card["storage_name"] or self.storage)
        self.root_hint = folder_of(card)  # saves o2n_card.use_root the questions
        self.made = set()

    # Reading.
    def list(self, path):
        return sorted(entry["name"] for entry in self.ask_about("list", path))

    def about(self, path):
        answer = self.ask_about("stat", path)
        if len(answer) == 1 and all(k in answer[0] for k in ("exists", "is_dir", "size")):
            return answer[0]
        raise CardError("invalid Windows MTP stat response")

    def exists(self, path):
        return self.about(path)["exists"]

    def is_dir(self, path):
        entry = self.about(path)
        return entry["exists"] and entry["is_dir"]

    def size(self, path):
        entry = self.about(path)
        return None if entry["is_dir"] or not entry["exists"] else entry["size"]

    def get(self, path, local):
        self.ask_about("get", path, os.fspath(local), size=self.size(path) or 0)

    # Writing.
    def mkdirs(self, path):
        path = self.owned(path)
        if path in self.made:
            return
        self.ask_about("mkdirs", path)
        self.made.add(path)

    def send(self, local, base, size, part, progress):
        self.remove(part)
        self.ask_about("put", self.owned(part), os.fspath(local),
                       "--offset", str(base), "--length", str(size), size=size)
        progress(size)

    def rename(self, src, dst):
        src, dst = self.owned(src), self.owned(dst)
        folder, name = posixpath.split(dst)
        if posixpath.dirname(src) != folder:
            raise CardError("Windows MTP rename requires the source and destination in one folder")
        self.ask_about("rename", src, name)
        self.made = without_folder(self.made, src)

    def take_off(self, operation, path):
        path = self.owned(path)
        answer = self.ask_about(operation, path, absent_ok=True)
        self.made = without_folder(self.made, path)
        return answer is not None

    def remove(self, path):
        return self.take_off("rm", path)

    def rmdir(self, path):
        return self.take_off("rmdir", path)
