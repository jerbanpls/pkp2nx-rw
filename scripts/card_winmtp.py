# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The SD card over USB (MTP) on Windows, through o2n-mtp.exe (src/mtp).

The helper does one operation per start: `o2n-mtp.exe <operation> <device>
<storage> <path> ...`. It answers with one JSON object a line and ends with
0, with 3 when the thing asked for is not there, or with another number and a
sentence on stderr. `put` tells on the way how much went: {"sent": bytes}.

The helper outlives a stopped copy for about half a minute: it sees its stdin close
and ends the transfer. Cut off in the middle of one, a console's USB app keeps
the half file's name taken until it is opened again."""
import contextlib
import json
import os
import posixpath
import queue
import subprocess
import threading
import time

from card_core import ROOT_NEW, ROOT_OLD, SWAPPED, CardError, without_folder
from card_mtp import WholeFileWay

NOT_THERE = 3
ANSWER_IN = 180     # seconds an operation may take, and
SLOWEST = 500_000   # for the bytes of a file, this many a second on top
TURNS = "", ".2", ".3"      # in the names of a half file, see _put
TAKEN = 16 << 20            # a copy that got this far had no trouble with its name
OWN_JOB = 0x01000000        # CREATE_BREAKAWAY_FROM_JOB
QUIET = 15          # seconds without a byte until the player is asked to look at the console
NO_ANSWER = "0x80070079"    # what Windows says when a console's USB app no longer answers
OPEN_AGAIN = "Close the USB file transfer app on the console, open it again, and try again"


class PutFailed(CardError):
    """The console did not take a file."""


class PutStuck(PutFailed):
    """The console took the name of a file and then nothing more."""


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
        self.turn = ""
        if not os.path.isfile(self.helper):
            raise CardError("Windows USB transfer needs %s. Install the Windows toolkit or "
                            "run ./scripts/build-mtp.sh in MSYS2 UCRT64." % self.helper)
        self.reconnect()

    def start(self, words):
        """The helper at work. Out of the app's job, which ends all of its
        programs at once, where that is allowed."""
        flags = subprocess.CREATE_NO_WINDOW
        for more in OWN_JOB, 0:
            try:
                return subprocess.Popen([self.helper, *words], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                        encoding="utf-8", errors="replace",
                                        creationflags=flags | more)
            except PermissionError:
                if not more:
                    raise
        return None

    def ask(self, operation, *args, absent_ok=False, size=0, sent=None, quiet=None):
        """The helper's answer, a list of dicts; None for "not there" with
        absent_ok. size: the bytes that move, for how long it may take. A
        console that sleeps answers no more, and Windows does not say so.
        sent(bytes so far) is called while a file goes, quiet() once each time
        nothing went for QUIET seconds."""
        def failed(why, kind=CardError):
            return kind("Windows MTP %s: %s" % (operation, why))
        until = time.monotonic() + ANSWER_IN + size / SLOWEST
        try:
            helper = self.start([operation, *args])
        except OSError as e:
            raise failed(e) from e
        # Read by threads: a helper that hangs in a driver does not even end
        # when it is killed, and its pipes stay open.
        lines, said = queue.Queue(), []

        def answers():
            for line in helper.stdout:
                lines.put(line)
            lines.put(None)
        reader = threading.Thread(target=answers, daemon=True)
        listener = threading.Thread(target=lambda: said.append(helper.stderr.read()), daemon=True)
        reader.start()
        listener.start()
        answer = []

        def next_line():
            left = max(until - time.monotonic(), 0)
            if quiet and left > QUIET:
                with contextlib.suppress(queue.Empty):
                    return lines.get(timeout=QUIET)
                quiet()
                left = max(until - time.monotonic(), 0)
            return lines.get(timeout=left)
        try:
            while (line := next_line()) is not None:
                if not line.strip():
                    continue
                row = json.loads(line)
                if not isinstance(row, dict):
                    raise ValueError("expected a JSON object on each line")
                if sent and "sent" in row:
                    sent(row["sent"])
                else:
                    answer.append(row)
            status = helper.wait(max(until - time.monotonic(), 1))
        except (queue.Empty, subprocess.TimeoutExpired) as e:
            helper.kill()
            raise failed("the console stopped answering. Wake it, open its USB file transfer app "
                         "again and reconnect the cable, then try again: finished files are "
                         "skipped") from e
        except ValueError as e:
            helper.kill()
            raise CardError("invalid Windows MTP %s response: %s" % (operation, e)) from e
        finally:
            with contextlib.suppress(OSError):
                helper.stdin.close()
        listener.join(5)
        if status == NOT_THERE and absent_ok:
            return None
        if status:
            why = "".join(said).strip() or "helper exited %s" % status
            if NO_ANSWER in why:
                raise failed("the console's USB app stopped answering. %s" % OPEN_AGAIN,
                             PutStuck if operation == "put" else CardError)
            raise failed(why,
                         PutFailed if operation == "put" and status == 1 else CardError)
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
        self.names = {}  # folder: what was in it before the first copy to it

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

    def part_of(self, path):
        return path + self.turn + ".part"

    def beside(self, path):
        return (*(path + turn + ".part" for turn in TURNS), path + ".old")

    def left(self, path):
        """What cut copies of this file left next to it."""
        folder = posixpath.dirname(path)
        if folder not in self.names:
            self.names[folder] = set(self.list(folder))
        return [p for p in self.beside(path) if posixpath.basename(p) in self.names[folder]]

    def tidy(self, path):
        """Removes one of those."""
        self.remove(path)
        self.names[posixpath.dirname(path)].discard(posixpath.basename(path))

    def whole(self, path):
        """Also under <path>.old, when promote was cut between its renames."""
        old = path + ".old"
        if old in self.left(path) and self.size(path) is None:
            self.names[posixpath.dirname(path)].discard(posixpath.basename(old))
            return old
        return super().whole(path)

    def _put(self, local, path, *rest):
        """Under another name when the console refuses the half file's: its USB
        app may still hold the one of a copy that was stopped, and does not
        list it. A file that got stuck before its first byte has one more try:
        Windows takes a minute and a half to give up on each."""
        path = self.owned(path)
        stuck = False
        try:
            for turn in TURNS:
                self.turn, self.moved = turn, 0
                try:
                    return super()._put(local, path, *rest)
                except PutFailed as e:
                    self.names.pop(posixpath.dirname(path), None)
                    if self.moved >= TAKEN:
                        raise
                    if isinstance(e, PutStuck):
                        if stuck or self.moved or turn == TURNS[-1]:
                            raise
                        stuck = True
                        print("  the console's USB app took no data; trying once more", flush=True)
                        continue
                    if turn == TURNS[-1]:
                        raise CardError("%s. %s" % (str(e).rstrip("."), OPEN_AGAIN)) from e
                    print("  %s; trying another name" % e, flush=True)
        finally:
            self.turn = ""
        return None

    def send(self, local, base, size, part, progress):
        path = self.owned(part)[:-len(self.part_of(""))]
        for half in self.left(path):
            if half != path + ".old" or self.size(path) is not None:
                self.tidy(half)

        def sent(so_far):
            progress(so_far - self.moved)
            self.moved = so_far
        self.moved = 0
        if size:
            progress(0)  # names the file: the first bytes may take a while
        self.ask_about("put", self.owned(part), os.fspath(local),
                       "--offset", str(base), "--length", str(size), size=size, sent=sent, quiet=progress.quiet)
        if self.moved < size or not size:  # nothing to tell, or an older helper
            sent(size)

    def promote(self, src, dst):
        """The old file goes last: after a delete a console may take most of a
        minute for its next answer, and dst must not be missing for so long."""
        if posixpath.basename(dst) in SWAPPED or self.size(dst) is None:
            super().promote(src, dst)
            return
        old = dst + ".old"
        self.rename(dst, old)
        try:
            self.rename(src, dst)
        except CardError:
            self.rename(old, dst)
            raise
        try:
            self.remove(old)
        except CardError as e:  # the next copy of this file tries again
            self.names.pop(posixpath.dirname(dst), None)
            print("  %s stays for now: %s" % (old, e), flush=True)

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
