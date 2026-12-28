# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Copies from the card to this computer: logs and crash reports, the modules
a game loaded, captures of the Album. Nothing on the card changes."""
import glob
import hashlib
import os
import posixpath
import re
import sys
import time
from pathlib import Path

import o2n_profile
from sdftp_common import MODULE_DIR, beside_exefs, die, game_folder, read_profile

REPORTS = ("/atmosphere/crash_reports", "/atmosphere/fatal_reports")
NEWEST = 3           # reports of each kind in a folder
SYSTEM = "0100000000000"  # how the title IDs of the system's own programs begin


def say_file(local, size=None):
    print("  %s (%d bytes)" % (local, os.path.getsize(local) if size is None else size))


# --- logs -------------------------------------------------------------------------

def pull_logs(card, dest, profile, repo):
    """The runtime's logs and the system's reports into the folder dest. With
    a profile: only that game's, at the top of dest."""
    count = 0
    for source, folder in log_folders(card, profile):
        names = [n for n in card.list(source) if not n.endswith(".part")]
        target = os.path.join(dest, folder) if folder else dest
        if names:
            os.makedirs(target, exist_ok=True)
        for name in names:
            local = os.path.join(target, name)
            try:
                card.get("%s/%s" % (source, name), local)
            except Exception as e:  # the game that runs has its own log open
                why = None if card.lost(e) else card.refusal(e)
                if not why:
                    raise
                if os.path.isfile(local) and not os.path.getsize(local):
                    os.remove(local)
                print("  %s/%s was not copied: %s" % (source, name, why))
                continue
            print("  %s/%s (%d bytes)" % (target, name, os.path.getsize(local)))
            count += 1
    if not count:
        print("  no logs on the card")
    os.makedirs(dest, exist_ok=True)
    titles = {"%016x" % read_profile(profile)["title_id"]} if profile else known_titles(repo)
    for source in REPORTS:
        for name in wanted_reports(card.list(source), titles):
            local = os.path.join(dest, "%s-%s" % (posixpath.basename(source), name))
            card.get("%s/%s" % (source, name), local)
            say_file(local)


def log_folders(card, profile):
    """[(folder on the card, folder below dest)]. A title from before each
    game had its own logs writes into the shared folder."""
    shared, games = card.home + "/logs", card.home + "/games"
    if profile:
        return [(game_folder(card, read_profile(profile)) + "/logs", ""), (shared, "shared")]
    return [(shared, "")] + [("%s/%s/logs" % (games, name), name)
                             for name in sorted(card.list(games))]


def known_titles(repo):
    """The title IDs of this checkout's profiles, as reports write them. Only
    that line is read: a profile without its local.ini counts too."""
    found = set()
    for path in (glob.glob(os.path.join(repo, "games", "*", o2n_profile.PROFILE_NAME)) +
                 glob.glob(os.path.join(repo, "private", "games", "*.ini"))):
        title = None
        try:
            for _, line in o2n_profile.lines(path):
                key, _, value = line.partition("=")
                if key.strip() == "title_id":
                    title = o2n_profile.value_of("title_id", value)
            if title is not None:
                found.add("%016x" % int(title, 0))
        except (o2n_profile.ProfileError, ValueError):
            pass
    return found


def wanted_reports(names, titles):
    """The newest reports of these titles, and those of the last two days of
    system programs: when the graphics driver stops, the report has the
    driver's name and not the game's. Names are <Unix time>_<title ID>..."""
    names = sorted(n for n in names if n[:1] != ".")
    ours = [n for n in names if any(t in n.lower() for t in titles)]
    recent = time.time() - 2 * 24 * 60 * 60

    def of_system(name):
        when, _, title = name.partition("_")
        try:
            return title.lower().startswith(SYSTEM) and int(when) >= recent
        except ValueError:
            return False

    return ours[-NEWEST:] + [n for n in names if of_system(n)][-NEWEST:]


def send_logs(folder, version, repo):
    """Sends a folder that pull_logs made to the home server that
    private/logs-send names. The report's number there."""
    repo, path = Path(repo), Path(folder).resolve()
    if not path.is_dir() or path.parent != (repo / "private/logs").resolve():
        raise ValueError("Choose a fetched folder under private/logs.")
    logdrop = load_logdrop()
    server = logdrop.read_config(repo / "private/logs-send")
    files = logdrop.pack_folder(path)
    if not files:
        raise ValueError("No text logs to send.")
    about = {"source": "desktop", "version": version, "fw": "unknown", "game": "all"}
    return logdrop.send(logdrop.build(about, files), *server)


def load_logdrop():
    """tools/logdrop/logdrop.py of this checkout as a module."""
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/logdrop"))
    try:
        import logdrop
    finally:
        del sys.path[0]
    return logdrop


# --- the modules a game loads while it runs ---------------------------------------------

def pull_modules(card, profile, dest=None):
    """The modules that the runtime saved on the card into dest, by default
    the modules folder of the dump. How many of them are the chosen update's;
    those of other updates do not stay."""
    prof = read_profile(profile)
    if dest is None:
        dest = beside_exefs(prof, MODULE_DIR)
    source = "%s/%s" % (game_folder(card, prof), MODULE_DIR)
    names = [n for n in card.list(source) if n.endswith(".nro")]
    if not names:
        die("no modules in %s. The runtime saves each module there when the game loads it: "
            "start the game on the console, play until it has loaded what you are after, then "
            "run this again. If there is still nothing, turn on Log Detail in the game's "
            "Troubleshooting settings (PKP2NX app), play again, and fetch the log, which then "
            "tells what went wrong: pull-logs" % source)
    # The card's folder has what every update loaded that ever ran. An
    # update's game data lists the SHA-256 of the modules it may load.
    listed = None
    if o2n_profile.versions(profile):
        listed = o2n_profile.nrr_hashes(os.path.expanduser(beside_exefs(prof, "romfs")))

    os.makedirs(dest, exist_ok=True)
    count = 0
    for name in names:
        remote, local = "%s/%s" % (source, name), os.path.join(dest, name)
        size = card.size(remote)
        if os.path.exists(local) and not module_fault(local, name, size):
            if is_listed(local, listed):
                print("  same     %s" % local)
                count += 1
            continue
        coming = local + ".part"
        card.get(remote, coming)
        fault = module_fault(coming, name, size)
        if fault or not is_listed(coming, listed):
            os.remove(coming)
            if fault:
                die("%s: %s" % (remote, fault))
            print("  left out %s: not a module of the chosen update" % name)
            continue
        os.replace(coming, local)
        say_file(local, size)
        count += 1
    if count:
        print("  %d module(s) in %s; keep them private like the dump they come from" %
              (count, dest))
    return count


def is_listed(path, hashes):
    """Whether the file is one of these SHA-256s; None: nothing is known."""
    if hashes is None:
        return True
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest() in hashes


def module_fault(path, name, size):
    """What is wrong with a copied module, or None. The runtime names a module
    by its build ID (src/runtime/ro.c), and an NRO tells its own size."""
    have = os.path.getsize(path)
    if have != size:
        return "got %d of %d bytes" % (have, size)
    with open(path, "rb") as f:
        head = f.read(0x60)
    if head[0x10:0x14] != b"NRO0" or len(head) != 0x60:
        return "not an NRO"
    if int.from_bytes(head[0x18:0x1C], "little") != size:
        return "its header tells another size than it has"
    if head[0x40:0x50].hex() + ".nro" != name:
        return "it holds another build ID than its name says"
    return None


# --- the Album ---------------------------------------------------------------------------

def pull_album(card, dest, last=None):
    """The captures that dest does not have yet; last: only the newest so
    many of the Album are looked at."""
    albums = [path for path in ["/emuMMC/%s/Nintendo/Album" % n for n in card.list("/emuMMC")] +
              ["/Nintendo/Album"] if card.list(path)]
    if not albums:
        die("no Album on the card, neither in /Nintendo nor in a folder of /emuMMC")
    # What a game saved itself is in Extra/<ID>, a small Album of its own.
    folders = albums + ["%s/Extra/%s" % (a, name) for a in albums
                        for name in card.list(a + "/Extra")]
    for digits in (4, 2, 2):  # year, month, day
        folders = ["%s/%s" % (f, name) for f in folders for name in card.list(f)
                   if re.fullmatch("[0-9]{%d}" % digits, name)]
    # A capture's name begins with its time.
    captures = sorted((name, folder) for folder in folders for name in card.list(folder))
    if last is not None:
        captures = captures[max(len(captures) - last, 0):]
    os.makedirs(dest, exist_ok=True)
    count = 0
    for name, folder in captures:
        local = os.path.join(dest, name)
        if not os.path.exists(local):
            card.get("%s/%s" % (folder, name), local + ".part")
            os.replace(local + ".part", local)
            say_file(local)
            count += 1
    print("  %d new capture(s) from %s" % (count, ", ".join(albums)))
