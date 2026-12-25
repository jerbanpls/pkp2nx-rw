# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The SD card through the console's FTP app (card_core.py).

The small FTP servers of the console differ in what they answer, so this way
asks only for what all of them do: a folder's names for "is it there", REST
with RETR, ABOR and a cut connection for a range of a file, APPE to go on with a
file that a stopped copy left."""
import contextlib
import errno
import hashlib
import os
import posixpath
from ftplib import FTP, error_perm, error_proto, error_reply, error_temp

from card_core import Card, CardError, CardLost, digest, ranges_to_check, without_folder

BLOCK = 1 << 16
ANSWER_IN = 20  # seconds, for a new connection
REPLY_IN = 60   # later: a console says that a file is there once its card has all of it
CUT_IN = 10     # for what it says to a transfer that this end cut short
# What an OSError of a network carries; one of a local file has another number.
NETWORK = {None, errno.EHOSTUNREACH, errno.ENETUNREACH, errno.ENETDOWN, errno.ETIMEDOUT}


def connect_from_env():
    """A connection to the console that the environment (.env) names."""
    env = os.environ.get
    host = env("O2N_FTP_HOST") or env("O2N_DEVICE_IP")
    if not host:
        raise CardError("no address of a console: put it in .env as O2N_FTP_HOST, or copy with "
                        "--via usb")
    port = int(env("O2N_FTP_PORT", "5000"))
    link = FTP()
    try:
        link.connect(host, port, timeout=ANSWER_IN)
    except UnicodeError:  # a name that can be no address, before any lookup
        raise CardError("%s is not an address. Enter the one the FTP app on the console shows."
                        % host) from None
    except ConnectionRefusedError as e:
        raise CardLost("cannot reach the console: something is at that address, but no FTP app on "
                        "port %d. Open the FTP app and compare the address it shows." % port) from e
    except OSError as e:
        raise CardLost("cannot reach the console: nothing answers at its address, port %d. Is it "
                        "awake, on the same network, and its FTP app open?" % port) from e
    try:
        link.login(env("O2N_FTP_USER", "anonymous"), env("O2N_FTP_PASS", ""))
    except error_perm as e:
        raise CardError("the FTP app on the console does not take this user name and password. "
                        "Compare them with the ones it shows, or leave both empty.") from e
    except (OSError, EOFError, error_temp, error_reply, error_proto) as e:
        raise CardLost("the console stopped answering. Is it awake, and its FTP app still open?") from e
    link.set_pasv(True)
    link.timeout = REPLY_IN  # of the connections for data
    link.sock.settimeout(REPLY_IN)
    return link


class Window:
    """The next `left` bytes of an open file, read as ftplib reads a file."""

    def __init__(self, f, left):
        self.f = f
        self.left = left

    def read(self, n):
        block = self.f.read(min(n, self.left)) if self.left else b""
        self.left -= len(block)
        return block


class FtpWay(Card):
    label = "FTP"
    verb = "uploaded"

    def __init__(self, connect):
        self.connect = connect
        self.ftp = connect()
        self.made = set()  # folders known to be on the card

    def reconnect(self):
        try:
            self.ftp.close()
        except Exception:
            pass  # it was broken already
        self.ftp = self.connect()

    def lost(self, error):
        if isinstance(error, error_temp):
            return not self.no_room(error)
        return super().lost(error) or \
            isinstance(error, (EOFError, ConnectionError, TimeoutError, error_proto, error_reply)) or \
            isinstance(error, OSError) and error.errno in NETWORK

    def no_room(self, error):
        return isinstance(error, (error_temp, error_perm)) and str(error)[:3] in ("452", "552")

    def close(self):
        try:
            self.ftp.quit()
        except Exception:
            pass

    # Reading.
    def list(self, path):
        try:
            answer = self.ftp.nlst(path)
        except (error_perm, error_temp) as e:
            # "Could not look" must not pass for "nothing there": what is on the card would be
            # written anew. 550 is the answer for no such folder; with another one the folder
            # above tells.
            folder, name = posixpath.split(path.rstrip("/"))
            if str(e)[:3] != "550" and (not name or name in self.list(folder)):
                raise self.unsure(path, e) from e
            return []
        names = map(posixpath.basename, answer)  # some servers send whole paths
        return sorted(n for n in names if n not in (".", ".."))

    def exists(self, path):
        folder, name = posixpath.split(path.rstrip("/"))
        return name in self.list(folder)

    def is_dir(self, path):
        try:
            self.ftp.cwd(path)
        except (error_perm, error_temp):
            return False
        self.ftp.cwd("/")
        return True

    def size(self, path):
        if not self.exists(path):
            return None
        why = "no size"
        try:
            self.ftp.voidcmd("TYPE I")
            size = self.ftp.size(path)
            if size is not None:
                return size
        except (error_perm, error_temp) as e:
            why = e
        if self.is_dir(path):
            return None
        raise self.unsure(path, why)

    @staticmethod
    def unsure(path, why):
        """The error for an answer that does not say what is on the card. After a passing
        trouble (4xx) steady() asks again on a new connection."""
        kind = CardLost if isinstance(why, error_temp) else CardError
        return kind("the FTP app on the console could not tell what is at %s (%s). Restart that "
                    "app, then try again" % (path, why))

    def get(self, path, local):
        with open(local, "wb") as f:
            self.ftp.retrbinary("RETR " + path, f.write, blocksize=BLOCK)

    def whole_digest(self, path):
        sha = hashlib.sha256()
        self.ftp.retrbinary("RETR " + path, sha.update, blocksize=BLOCK)
        return sha.hexdigest()

    def range_digest(self, path, start, length):
        """SHA-256 of a range: the server sends from `start` on, and this end
        hangs up after `length` bytes. Some servers only notice when they are
        told to stop as well."""
        sha = hashlib.sha256()
        data = self.ftp.transfercmd("RETR " + path, rest=start)
        try:
            while length > 0:
                block = data.recv(min(BLOCK, length))
                if not block:
                    break
                sha.update(block)
                length -= len(block)
            self.ftp.putcmd("ABOR")
        finally:
            data.close()
        self.ftp.sock.settimeout(CUT_IN)
        for _answer in ("the transfer", "ABOR"):
            with contextlib.suppress(error_temp, error_perm):  # 426: cut short; 502: no ABOR
                self.ftp.voidresp()
        self.ftp.sock.settimeout(REPLY_IN)
        return sha.hexdigest()

    def holds(self, local, base, size, path, full):
        with open(local, "rb") as f:
            if full:
                return self.whole_digest(path) == digest(f, base, size)
            for start, length in ranges_to_check(size, False):
                if self.range_digest(path, start, length) != digest(f, base + start, length):
                    return False
        return True

    # Writing.
    def mkdirs(self, path):
        folder = ""
        for name in self.owned(path).strip("/").split("/"):
            folder += "/" + name
            if folder in self.made:
                continue
            if not self.exists(folder):
                try:
                    self.ftp.mkd(folder)
                except error_perm as e:
                    # Some servers do not list a folder and still refuse to
                    # make it, since it is there.
                    if "exist" not in str(e).lower():
                        raise
            self.made.add(folder)

    def send(self, local, base, size, part, progress):
        there = self.size(part)
        if there is not None and there > size:  # left by a copy of something else
            self.remove(part)
            there = None
        if there == size:
            return there
        # Without a .part this also makes the file of 0 bytes.
        there = there or 0
        progress.skip = there
        command = "%s %s" % ("APPE" if there else "STOR", self.owned(part))
        with open(local, "rb") as f:
            f.seek(base + there)
            self.ftp.storbinary(command, Window(f, size - there), blocksize=BLOCK,
                                callback=lambda block: progress(len(block)))
        return there

    def rename(self, src, dst):
        self.ftp.rename(self.owned(src), self.owned(dst))
        self.made = without_folder(self.made, src)

    def remove(self, path):
        path = self.owned(path)
        try:
            self.ftp.delete(path)
        except error_perm:
            return False
        return True

    def rmdir(self, path):
        target = self.owned(path)
        try:
            self.ftp.rmd(target)
        except error_perm:
            return False
        self.made = without_folder(self.made, path)
        return True
