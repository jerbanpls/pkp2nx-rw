"""The console's SD card for scripts/sdftp.py, three ways:

  ftp            the console's FTP app (O2N_FTP_HOST, O2N_FTP_PORT,
                 O2N_FTP_USER, O2N_FTP_PASS in .env); the default
  usb            the console's USB file transfer app (MTP), reached through
                 Windows Portable Devices or Linux gio (GLib and gvfs-mtp).
                 Looks for switch/pkp2nx (or the older switch/ounce2nx), then
                 a storage with a switch folder.
                 Linux also accepts gio URIs (mtp://..., file:///...).
  <card folder>  the card itself, mounted on this computer (a card reader)

Paths are the card's, from its root (/switch/pkp2nx/...). Every way lists,
reads and writes the same. A file is written to <name>.part, checked, and
then replaces <name>; one that is already there with the same bytes is left
alone. The checks: size plus SHA-256 of sampled 1 MiB ranges (FTP and a
mounted card), size only over MTP (its app serves whole files only); full=True
compares the SHA-256 of the whole file (over MTP by reading it back into a
temporary file). Only FTP resumes a .part that a stopped copy left. Over gio,
a file whose name starts with '-' is written in place and then checked
(gio rename reads such a name as an option).
"""
import hashlib
import json
import ntpath
import os
import posixpath
import re
import shutil
import subprocess
import tempfile
import time
from ftplib import FTP, error_perm, error_temp

from contextvars import ContextVar

# The PKP2NX folder. Setups from before PKP1.2-pre3 have the old name until
# the game renames it (include/o2n/sdroot.h); the PC never renames it and
# uses whichever the card has (use_root, called by open_card).
ROOT_NEW = "/switch/pkp2nx"
ROOT_OLD = "/switch/ounce2nx"
ROOT = ROOT_NEW
# Setters of modules that keep their own copy of ROOT (sdftp): use_root
# calls each with the folder.
ROOT_USERS = []


def pick_root(exists):
    """The console's rule (o2n_sd_pick): the new folder if it exists (beside
    the old one: when it has games/), else the old one if it exists, else
    the new one."""
    if exists(ROOT_NEW) and (exists(ROOT_NEW + "/games") or not exists(ROOT_OLD)):
        return ROOT_NEW
    if exists(ROOT_OLD):
        return ROOT_OLD
    return ROOT_NEW


def use_root(card):
    """Sets ROOT to the folder this card uses; returns it."""
    global ROOT
    # USB on Windows: the helper's storage listing already said which.
    ROOT = getattr(card, "root_hint", None) or pick_root(card.exists)
    for setter in ROOT_USERS:
        setter(ROOT)
    return ROOT

RESCUE_DIR = "/switch/PKP2NX-Rescue"
RESCUE_APP = RESCUE_DIR + "/PKP2NX-Rescue.nro"
_copying_rescue = ContextVar("copying_rescue", default=False)


def put_rescue(card, local):
    # Only this operation can write the separate homebrew launcher.
    token = _copying_rescue.set(True)
    try:
        card.put(local, RESCUE_APP, full=True)
        if not card.same(local, 0, os.path.getsize(local), RESCUE_APP, True):
            raise CardError("Rescue failed final verification")
    finally:
        _copying_rescue.reset(token)

SAMPLE = 1 << 20
CHUNK = 4 << 20


class CardError(Exception):
    pass


def owned(path):
    """path, if it lies under ROOT: everything is written only there."""
    path = posixpath.normpath(path)
    if _copying_rescue.get() and path in (RESCUE_DIR, RESCUE_APP, RESCUE_APP + ".part"):
        return path
    if path != ROOT and not path.startswith(ROOT + "/"):
        raise CardError("refusing to write outside %s: %s" % (ROOT, path))
    return path


def file_sha256(f, offset, length):
    h = hashlib.sha256()
    f.seek(offset)
    left = length
    while left > 0:
        b = f.read(min(left, 1 << 20))
        if not b:
            break
        h.update(b)
        left -= len(b)
    return h.hexdigest()


def sample_offsets(size):
    if size <= 8 * SAMPLE:
        return [(0, size)]
    step = (size - SAMPLE) // 7
    return [(k * step, SAMPLE) for k in range(8)]


def copy_range(src, base, size, dst, progress=None):
    """size bytes of the file src from base into a new file dst."""
    with open(src, "rb") as f, open(dst, "wb") as o:
        f.seek(base)
        left = size
        while left > 0:
            b = f.read(min(left, CHUNK))
            if not b:
                raise CardError("%s ended early" % src)
            o.write(b)
            left -= len(b)
            if progress:
                progress(len(b))
        o.flush()
        os.fsync(o.fileno())


class Progress:
    """A line every 30 s while one file of a larger copy goes."""

    def __init__(self, name, size, done_before, total):
        self.name, self.size, self.before, self.total = name, size, done_before, total
        self.sent, self.skip, self.t0 = 0, 0, time.time()  # skip: resumed from
        self.last = self.t0

    def __call__(self, n):
        self.sent += n
        now = time.time()
        if now - self.last < 30:
            return
        self.last = now
        rate = self.sent / 1e6 / max(now - self.t0, 1e-3)
        done = self.before + self.skip + self.sent
        print("    %s: %.0f/%.0f MB, %.1f MB/s, all files %.1f/%.1f GB, ~%d min left" %
              (self.name, (self.skip + self.sent) / 1e6, self.size / 1e6, rate, done / 1e9,
               self.total / 1e9,
               (self.total - done) / 1e6 / max(rate, 1e-3) / 60), flush=True)


def moved_away(made, src):
    """The folders known to be made, without src and what it held (a renamed
    folder: a later copy there makes it again)."""
    src = src.rstrip("/")
    return {m for m in made if m != src and not m.startswith(src + "/")}


class Card:
    """What every way does; the ways supply the primitives below."""

    label = ""
    verb = "copied"
    checks = ("size + sampled sha256", "sha256")
    resumes = False  # a .part left by a stopped copy is continued

    # --- primitives ---------------------------------------------------
    def list(self, path):
        """The names in a folder ([] if there is none)."""
        raise NotImplementedError

    def size(self, path):
        """A file's size, None if there is none."""
        raise NotImplementedError

    def exists(self, path):
        raise NotImplementedError

    def get(self, path, local):
        """Copies a file to the local path."""
        raise NotImplementedError

    def remove(self, path):
        """True if a file was removed (a folder is not)."""
        raise NotImplementedError

    def is_dir(self, path):
        """True for a folder (a link to one is not)."""
        raise NotImplementedError

    def rmdir(self, path):
        """True if an empty folder was removed."""
        raise NotImplementedError

    def mkdirs(self, path):
        raise NotImplementedError

    def rename(self, src, dst):
        raise NotImplementedError

    def promote(self, src, dst):
        if self.size(dst) is not None:
            self.remove(dst)
        self.rename(src, dst)

    def send(self, local, base, size, part, progress):
        """size bytes of local from base into the file part."""
        raise NotImplementedError

    def holds(self, local, base, size, path, full):
        """True if path, of that size already, holds those bytes."""
        raise NotImplementedError

    def reconnect(self):
        pass

    def close(self):
        pass

    # --- built on them --------------------------------------------------
    def read(self, path):
        """A small file's bytes, None if there is none."""
        if self.size(path) is None:
            return None
        d = tempfile.mkdtemp(prefix="o2n-card-")
        try:
            local = os.path.join(d, "file")
            self.get(path, local)
            with open(local, "rb") as f:
                return f.read()
        finally:
            shutil.rmtree(d, ignore_errors=True)

    def same(self, local, base, size, path, full):
        return self.size(path) == size and self.holds(local, base, size, path, full)

    def put(self, local, path, full=False, base=0, size=None, done_before=0, total=None,
            quiet=False):
        """local (size bytes from base; default all) to path, through
        path.part, checked; nothing when path holds them already. Returns the
        size."""
        path = owned(path)
        size = os.path.getsize(local) - base if size is None else size
        check = self.checks[1 if full else 0]
        if self.same(local, base, size, path, full):
            # Counted as done, so a progress (the app's bar) moves while
            # files are checked, not only while they are sent.
            Progress(posixpath.basename(path), size, done_before,
                     size if total is None else total)(size)
            if not quiet:
                print("  same     %s" % path, flush=True)
            return size
        self.mkdirs(posixpath.dirname(path))
        part = self.part_of(path)
        t0 = time.time()
        have = self.send(local, base, size, part,
                         Progress(posixpath.basename(path), size, done_before,
                                  size if total is None else total)) or 0
        dt = time.time() - t0
        if not self.same(local, base, size, part, full):
            self.remove(part)
            raise CardError("verification failed for %s (the copy differs); removed it, run "
                            "again" % path)
        if part != path:
            self.promote(part, path)
        print("  %-8s %s (%d bytes%s, %.1f MB/s, %s ok)" %
              (self.verb, path, size, ", resumed at %d" % have if have else "",
               (size - have) / 1e6 / max(dt, 1e-3), check), flush=True)
        return size

    def part_of(self, path):
        """Where put writes path before it is checked and renamed into place."""
        return path + ".part"

    def remove_tree(self, path, done=None):
        """Deletes a file, or a folder and everything in it; a link is
        deleted, never followed. Gone already: nothing to do. done(path) after
        each file or folder; CardError for one that does not go."""
        path = owned(path)
        if not self.is_dir(path):
            if self.remove(path):
                if done:
                    done(path)
            elif self.exists(path):
                raise CardError("cannot delete %s" % path)
            return
        for name in self.list(path):
            if name not in (".", "..") and "/" not in name:
                self.remove_tree(path + "/" + name, done)
        if self.rmdir(path):
            if done:
                done(path)
        elif self.exists(path):
            raise CardError("cannot delete the folder %s" % path)

    def put_bytes(self, data, path):
        """Small data to path, checked in full."""
        d = tempfile.mkdtemp(prefix="o2n-card-")
        try:
            local = os.path.join(d, "data")
            with open(local, "wb") as f:
                f.write(data)
            self.put(local, path, full=True)
        finally:
            shutil.rmtree(d, ignore_errors=True)


class FtpCard(Card):
    verb = "uploaded"
    resumes = True

    def __init__(self, connect):
        self.connect = connect
        self.ftp = connect()
        self.label = "FTP"
        self.made = set()

    def reconnect(self):
        try:
            self.ftp.close()
        except Exception:
            pass
        self.ftp = self.connect()

    def close(self):
        try:
            self.ftp.quit()
        except Exception:
            pass

    def list(self, path):
        try:
            return sorted(posixpath.basename(n) for n in self.ftp.nlst(path)
                          if posixpath.basename(n) not in (".", ".."))
        except (error_perm, error_temp):
            return []

    def exists(self, path):
        parent, name = posixpath.split(path.rstrip("/"))
        return name in self.list(parent)

    def size(self, path):
        if not self.exists(path):
            return None
        try:
            self.ftp.voidcmd("TYPE I")
            return self.ftp.size(path)
        except error_perm:
            return None

    def get(self, path, local):
        with open(local, "wb") as f:
            self.ftp.retrbinary("RETR " + path, f.write, blocksize=1 << 16)

    def remove(self, path):
        try:
            self.ftp.delete(owned(path))
            return True
        except error_perm:
            return False

    def is_dir(self, path):
        try:
            self.ftp.cwd(path)
        except (error_perm, error_temp):
            return False
        self.ftp.cwd("/")
        return True

    def rmdir(self, path):
        try:
            self.ftp.rmd(owned(path))
        except error_perm:
            return False
        self.made = moved_away(self.made, path)
        return True

    def mkdirs(self, path):
        cur = ""
        for p in owned(path).strip("/").split("/"):
            cur += "/" + p
            if cur not in self.made and not self.exists(cur):
                try:
                    self.ftp.mkd(cur)
                except error_perm as e:
                    # Some FTP servers answer a folder check wrongly and
                    # then refuse to make a folder that is already there.
                    if "exist" not in str(e).lower():
                        raise
            self.made.add(cur)

    def rename(self, src, dst):
        self.ftp.rename(owned(src), owned(dst))
        self.made = moved_away(self.made, src)

    def sha256(self, path):
        h = hashlib.sha256()
        self.ftp.retrbinary("RETR " + path, h.update, blocksize=1 << 16)
        return h.hexdigest()

    def range_sha256(self, path, offset, length):
        """SHA-256 of length bytes at offset, read with REST + RETR and cut short."""
        h = hashlib.sha256()
        conn = self.ftp.transfercmd("RETR " + path, rest=offset)
        left = length
        try:
            while left > 0:
                b = conn.recv(min(left, 1 << 16))
                if not b:
                    break
                h.update(b)
                left -= len(b)
        finally:
            conn.close()
        try:
            self.ftp.voidresp()  # 226, or 426 because the transfer was cut short
        except Exception:
            pass
        return h.hexdigest()

    def holds(self, local, base, size, path, full):
        with open(local, "rb") as f:
            if full:
                return self.sha256(path) == file_sha256(f, base, size)
            return all(self.range_sha256(path, off, n) == file_sha256(f, base + off, n)
                       for off, n in sample_offsets(size))

    def send(self, local, base, size, part, progress):
        have = self.size(part) or 0
        if have > size:
            self.remove(part)
            have = 0
        if have < size:
            progress.skip = have
            with open(local, "rb") as f:
                f.seek(base + have)
                self.ftp.storbinary(("APPE " if have else "STOR ") + owned(part),
                                    Slice(f, size - have), blocksize=1 << 16,
                                    callback=lambda b: progress(len(b)))
        return have


class Slice:
    """At most n bytes of f from where it is, for storbinary."""

    def __init__(self, f, n):
        self.f, self.n = f, n

    def read(self, k):
        k = min(k, self.n)
        b = self.f.read(k) if k > 0 else b""
        self.n -= len(b)
        return b


class LocalCard(Card):
    """The card mounted on this computer: root is its folder."""

    def __init__(self, root):
        root = os.path.expanduser(root)
        if os.name == "nt":
            if re.fullmatch(r"[A-Za-z]:", root):
                root += "\\"
            elif ntpath.splitdrive(root)[0] and not ntpath.isabs(root):
                raise CardError("use an absolute drive path for the card: %s" % root)
        root = os.path.realpath(root)
        if not os.path.isdir(root):
            raise CardError("%s is not a folder (the card's root, mounted)" % root)
        self.root = root
        self.label = "the card at %s" % root

    def at(self, path):
        parts = path.strip("/").split("/") if path != "/" else []
        if not path.startswith("/") or path.startswith("//") or any(
                p in (".", "..") or "\\" in p or ":" in p or "\0" in p or
                (os.name == "nt" and p.endswith((" ", "."))) for p in parts):
            raise CardError("invalid card path: %s" % path)
        dest = os.path.join(self.root, *parts)
        # Reads also serve console folders such as Nintendo/Album. Paths under
        # our subtree must resolve within that subtree, including on Windows.
        boundary = self.root
        card_path = posixpath.normpath(path)
        if os.name == "nt":
            card_path = card_path.lower()
        if card_path == ROOT or card_path.startswith(ROOT + "/"):
            boundary = os.path.join(self.root, *ROOT.strip("/").split("/"))
        if card_path.lower() in (RESCUE_DIR.lower(), RESCUE_APP.lower(), RESCUE_APP.lower() + ".part"):
            boundary = os.path.join(self.root, "switch", "PKP2NX-Rescue")
            if os.path.islink(dest):
                raise CardError("Unexpected link in Rescue path")
        norm = os.path.normcase
        resolved = os.path.realpath(dest)
        try:
            inside = norm(os.path.commonpath([boundary, resolved])) == norm(boundary)
        except ValueError:  # different drives
            inside = False
        if not inside:
            raise CardError("card path leaves %s: %s" % (boundary, path))
        return dest

    def list(self, path):
        try:
            return sorted(os.listdir(self.at(path)))
        except OSError:
            return []

    def exists(self, path):
        return os.path.exists(self.at(path))

    def size(self, path):
        p = self.at(path)
        return os.path.getsize(p) if os.path.isfile(p) else None

    def get(self, path, local):
        shutil.copyfile(self.at(path), local)

    def remove(self, path):
        try:
            os.remove(self.at(owned(path)))
            return True
        except (FileNotFoundError, IsADirectoryError, PermissionError):
            # A folder: PermissionError on some systems (macOS unlink).
            return False

    def is_dir(self, path):
        p = self.at(path)
        return os.path.isdir(p) and not os.path.islink(p)

    def rmdir(self, path):
        try:
            os.rmdir(self.at(owned(path)))
            return True
        except OSError:
            return False

    def mkdirs(self, path):
        os.makedirs(self.at(owned(path)), exist_ok=True)

    def rename(self, src, dst):
        os.replace(self.at(owned(src)), self.at(owned(dst)))

    promote = rename

    def holds(self, local, base, size, path, full):
        ranges = [(0, size)] if full else sample_offsets(size)
        with open(local, "rb") as a, open(self.at(path), "rb") as b:
            return all(file_sha256(a, base + off, n) == file_sha256(b, off, n)
                       for off, n in ranges)

    def send(self, local, base, size, part, progress):
        copy_range(local, base, size, self.at(owned(part)), progress)
        return 0


def gio(*args, check=True):
    """Runs gio (GLib's file tool: gvfs reaches MTP devices); its result."""
    try:
        p = subprocess.run(["gio"] + list(args), capture_output=True, text=True)
    except OSError as e:
        raise CardError("gio: %s (install glib2 and gvfs-mtp for USB)" % e)
    if check and p.returncode != 0:
        raise CardError("gio %s: %s" % (" ".join(args), (p.stderr or p.stdout).strip()))
    return p


def pick_storage(storages, has):
    """The storage that holds switch/pkp2nx or switch/ounce2nx; on a card
    PKP2NX never reached, the one storage with a switch folder (the homebrew
    SD card), where the first copy makes switch/pkp2nx. None when neither is
    clear. has(uri) tells whether a path exists."""
    with_root = [s for s in storages if has(s + ROOT_NEW) or has(s + ROOT_OLD)]
    if with_root:
        return with_root[0]
    with_switch = [s for s in storages if has(s + "/switch")]
    return with_switch[0] if len(with_switch) == 1 else None


def mtp_card():
    """The root of the MTP storage (a console's USB file transfer app) to
    use (pick_storage), mounting MTP devices gio lists."""
    out = gio("mount", "-li").stdout
    roots = sorted({l.split("activation_root=")[1].strip() for l in out.splitlines()
                    if "activation_root=mtp://" in l})
    mounted = [l.split("->")[1].strip() for l in out.splitlines()
               if l.strip().startswith("Mount(") and "mtp://" in l]
    for r in roots:
        if not any(m.startswith(r) for m in mounted):
            gio("mount", r, check=False)
    storages = []
    # A device can be listed both as activation root and as mount: once each.
    for r in dict.fromkeys(x.rstrip("/") + "/" for x in roots + mounted):
        for storage in gio("list", r, check=False).stdout.split("\n"):
            storage = storage.strip()
            if storage and r + storage not in storages:
                storages.append(r + storage)
    found = pick_storage(storages,
                         lambda uri: gio("info", uri, check=False).returncode == 0)
    if found:
        return found
    if not storages:
        raise CardError("no console found over USB: is the console's USB file transfer app "
                        "running and the cable in?")
    # Short: gio mount -li lists every drive of this computer.
    raise CardError("no SD card with switch/pkp2nx, and not exactly one with a switch "
                    "folder, among the %d USB (MTP) storages found. On a new card, make the "
                    "folder switch on its SD card, or copy once over FTP." % len(storages))


class MtpCard(Card):
    checks = ("size", "sha256")

    def room(self, size, what):
        free = shutil.disk_usage(self.tmpdir).free
        if free < size + (256 << 20):
            raise CardError("%.1f GiB free in %s, %.1f GiB needed for %s; give --tmp DIR on a "
                            "drive with room" % (free / (1 << 30), self.tmpdir,
                                                 size / (1 << 30), what))

    def holds(self, local, base, size, path, full):
        if not full:
            return True
        self.room(size, "reading %s back" % posixpath.basename(path))
        with tempfile.TemporaryDirectory(prefix="o2n-readback-", dir=self.tmpdir,
                                         ignore_cleanup_errors=True) as d:
            back = os.path.join(d, "file")
            self.get(path, back)
            with open(local, "rb") as a, open(back, "rb") as b:
                return file_sha256(a, base, size) == file_sha256(b, 0, os.path.getsize(back))


class GioCard(MtpCard):
    """A card reached with gio: over USB (MTP), or any gio URI."""

    def __init__(self, uri, tmpdir):
        self.uri = uri.rstrip("/")
        self.tmpdir = tmpdir
        self.label = "USB (%s)" % self.uri if self.uri.startswith("mtp://") else self.uri
        self.made = set()

    def at(self, path):
        return self.uri + "/" + path.strip("/")

    def list(self, path):
        p = gio("list", self.at(path), check=False)
        return sorted(n.strip() for n in p.stdout.splitlines() if n.strip()) \
            if p.returncode == 0 else []

    def exists(self, path):
        return gio("info", self.at(path), check=False).returncode == 0

    def size(self, path):
        p = gio("info", "-a", "standard::size,standard::type", self.at(path), check=False)
        if p.returncode != 0 or "standard::type: 2" in p.stdout:  # 2: a folder
            return None
        for line in p.stdout.splitlines():
            if "standard::size:" in line:
                return int(line.split(":")[-1].strip())
        return None

    def get(self, path, local):
        p = gio("copy", self.at(path), local, check=False)
        if p.returncode != 0:
            raise CardError("reading %s failed: %s" % (path, (p.stderr or p.stdout).strip()))

    def remove(self, path):
        if self.is_dir(path):
            return False
        return gio("remove", self.at(owned(path)), check=False).returncode == 0

    def is_dir(self, path):
        p = gio("info", "-a", "standard::type", self.at(path), check=False)
        return p.returncode == 0 and "standard::type: 2" in p.stdout  # 2: a folder

    def rmdir(self, path):
        if not self.is_dir(path) or self.list(path):
            return False
        if gio("remove", self.at(owned(path)), check=False).returncode != 0:
            return False
        self.made = moved_away(self.made, self.at(path))
        return True

    def mkdirs(self, path):
        uri = self.at(owned(path))
        if uri in self.made:
            return
        p = gio("mkdir", "-p", uri, check=False)  # an existing folder is an error
        if p.returncode != 0 and gio("info", uri, check=False).returncode != 0:
            raise CardError("gio mkdir -p %s: %s" % (uri, (p.stderr or p.stdout).strip()))
        self.made.add(uri)

    def part_of(self, path):
        # gio rename takes the new name as an argument, and its option parser
        # reads a name that starts with '-' as an option: it accepts no '--'
        # before it, and gio move fails over MTP. Such a file (one game's
        # bulletcache/-1954451011.bin) is written in place, checked after.
        return path if posixpath.basename(path).startswith("-") else path + ".part"

    def rename(self, src, dst):
        gio("rename", self.at(owned(src)), posixpath.basename(dst))
        self.made = moved_away(self.made, self.at(src))

    def send(self, local, base, size, part, progress):
        self.remove(part)
        src, d = local, None
        if base != 0 or size != os.path.getsize(local):
            # A part of a big file: an MTP copy sends a whole file of known size.
            self.room(size, "a part of %s" % os.path.basename(local))
            d = tempfile.mkdtemp(prefix="o2n-part-", dir=self.tmpdir)
            src = os.path.join(d, "part")
            copy_range(local, base, size, src)
        try:
            p = gio("copy", src, self.at(owned(part)), check=False)
        finally:
            if d:
                shutil.rmtree(d, ignore_errors=True)
        if p.returncode != 0:
            self.remove(part)
            raise CardError("gio copy to %s failed (%s); run again (finished files are "
                            "skipped)" % (part, (p.stderr or p.stdout).strip()))
        return 0


def win_mtp_helper(repo=None):
    root = repo or os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    return os.path.join(root, "external", "bin", "o2n-mtp.exe")


class WinMtpCard(MtpCard):
    """A USB card reached through the toolkit's Windows Portable Devices helper."""

    def __init__(self, tmpdir, repo=None):
        self.helper = win_mtp_helper(repo)
        if not os.path.isfile(self.helper):
            raise CardError("Windows USB transfer needs %s. Install the Windows toolkit or "
                            "run ./scripts/build-mtp.sh in MSYS2 UCRT64." % self.helper)
        self.tmpdir = tmpdir
        self.reconnect()

    def _invoke(self, operation, *args, missing_ok=False):
        try:
            result = subprocess.run([self.helper, operation, *args], capture_output=True,
                                    encoding="utf-8", stdin=subprocess.DEVNULL,
                                    creationflags=subprocess.CREATE_NO_WINDOW)
        except (OSError, UnicodeError) as e:
            raise CardError("Windows MTP %s: %s" % (operation, e)) from e
        if missing_ok and result.returncode == 3:  # Helper's object-not-found exit status.
            return None
        if result.returncode != 0:
            detail = result.stderr.strip() or "helper exited %s" % result.returncode
            raise CardError("Windows MTP %s: %s" % (operation, detail))
        try:
            rows = [json.loads(line) for line in result.stdout.split("\n") if line.strip()]
            if any(not isinstance(row, dict) for row in rows):
                raise ValueError("expected a JSON object on each line")
            return rows
        except ValueError as e:
            raise CardError("invalid Windows MTP %s response: %s" % (operation, e)) from e

    def _at(self, operation, path, *args, **kwargs):
        return self._invoke(operation, self.device, self.storage, path.strip("/"),
                            *args, **kwargs)

    def reconnect(self):
        storages = self._invoke("storages")
        if not storages:
            raise CardError("no MTP device with storage found over USB: start the console's USB "
                            "file transfer app and connect the cable")
        for key, folder in (("has_root", ROOT_NEW), ("has_switch", "/switch")):
            matches = [s for s in storages if s.get(key)]
            if len(matches) > 1:
                raise CardError("multiple USB (MTP) storages have %s; disconnect the other "
                                "devices or storages and try again" % folder)
            if matches:
                selected = matches[0]
                self.device, self.storage = selected["device_id"], selected["storage_id"]
                # "root": the folder's name (helpers before PKP1.2-pre3 only
                # had has_root, for the old name).
                name = selected.get("root")
                self.root_hint = ("/switch/" + name if name in ("pkp2nx", "ounce2nx") else
                                  ROOT_OLD if selected.get("has_root") else ROOT_NEW)
                name = selected["device_name"] or self.device
                storage_name = selected["storage_name"] or self.storage
                self.label = "USB (%s / %s)" % (name, storage_name)
                self.made = set()
                return
        raise CardError("no USB (MTP) storage has %s or /switch. On a new card, create the "
                        "switch folder or copy once over FTP." % ROOT_NEW)

    # Card.read downloads through get, and Card.close has no session to release.
    def list(self, path):
        return sorted(row["name"] for row in self._at("list", path))

    def _stat(self, path):
        rows = self._at("stat", path)
        if len(rows) != 1 or not {"exists", "is_dir", "size"} <= rows[0].keys():
            raise CardError("invalid Windows MTP stat response")
        return rows[0]

    def exists(self, path):
        return self._stat(path)["exists"]

    def size(self, path):
        stat = self._stat(path)
        return stat["size"] if stat["exists"] and not stat["is_dir"] else None

    def mkdirs(self, path):
        path = owned(path)
        if path not in self.made:
            self._at("mkdirs", path)
            self.made.add(path)

    def _delete(self, operation, path):
        path = owned(path)
        removed = self._at(operation, path, missing_ok=True) is not None
        self.made = moved_away(self.made, path)
        return removed

    def remove(self, path):
        return self._delete("rm", path)

    def is_dir(self, path):
        stat = self._stat(path)
        return stat["exists"] and stat["is_dir"]

    def rmdir(self, path):
        return self._delete("rmdir", path)

    def rename(self, src, dst):
        src, dst = owned(src), owned(dst)
        if posixpath.dirname(src) != posixpath.dirname(dst):
            raise CardError("Windows MTP rename requires the source and destination in one folder")
        self._at("rename", src, posixpath.basename(dst))
        self.made = moved_away(self.made, src)

    def get(self, path, local):
        self._at("get", path, os.fspath(local))

    def send(self, local, base, size, part, progress):
        part = owned(part)
        self.remove(part)
        self._at("put", part, os.fspath(local), "--offset", str(base), "--length", str(size))
        progress(size)
        return 0


def ftp_connect():
    host = os.environ.get("O2N_FTP_HOST") or os.environ.get("O2N_DEVICE_IP")
    if not host:
        raise CardError("set O2N_FTP_HOST (in .env) to the console's address, or use "
                        "--via usb")
    port = int(os.environ.get("O2N_FTP_PORT", "5000"))
    ftp = FTP()
    try:
        ftp.connect(host, port, timeout=20)
    except OSError as e:
        raise CardError("cannot reach %s:%d (%s). Is the FTP app running on the console?" %
                        (host, port, e))
    ftp.login(os.environ.get("O2N_FTP_USER", "anonymous"), os.environ.get("O2N_FTP_PASS", ""))
    ftp.set_pasv(True)
    return ftp


def open_card(via, tmpdir=None, *, repo=None):
    """The card the way via names: 'ftp' (or empty), 'usb' (or 'mtp'), a gio
    URI, or the folder of a mounted card."""
    via = (via or "ftp").strip()
    tmpdir = tmpdir or tempfile.gettempdir()
    if via == "ftp":
        card = FtpCard(ftp_connect)
    elif via in ("usb", "mtp"):
        card = WinMtpCard(tmpdir, repo) if os.name == "nt" else GioCard(mtp_card(), tmpdir)
    elif "://" in via:
        card = GioCard(via, tmpdir)
    else:
        card = LocalCard(via)
    try:
        use_root(card)
    except BaseException:
        card.close()
        raise
    return card
