# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Copies the dump's game data (RomFS) and its add-on content to the card.

The runtime takes game data in two forms (include/o2n/romfs.h): a folder with
the dump's own files, a file too big for FAT32 as numbered parts, or a pack of
a few big files with an index. In both a copy that stopped part way must show:
the folder form has a list beside it that is written first, the pack has no
index until all its parts are there."""
import collections
import functools
import os
import re
import sys
import tempfile
import time
from ftplib import error_temp

from sdftp_common import ROMFS_PACK_SUFFIX, beside_exefs, die

PARTS_SUFFIX = ".o2n-parts"    # a folder with the parts of one file
PARTS_LIMIT = 64
EXPECT_SUFFIX = ".o2n-expect"  # what the folder should hold, for the launcher
FOLDER_LIMIT = 32768           # files and empty folders the runtime takes
TRIES = 5
PAUSE = 10                     # seconds before a new connection

say = functools.partial(print, flush=True)

# A range of a local file and where it goes, relative to the folder on the card.
Piece = collections.namedtuple("Piece", "local name start size")
# Files from `whole` bytes on go in parts of `part` bytes.
Cut = collections.namedtuple("Cut", "whole part")


def pieces(folder, cut):
    """The Pieces of a RomFS folder, the smallest first: a copy that stops
    early has most files done."""
    out = []
    for where, folders, files in os.walk(folder):
        folders.sort()
        for name in sorted(files + folders):
            if name.endswith(PARTS_SUFFIX):
                die("%s ends in %s, which the runtime reads as a file in parts" %
                    (os.path.join(where, name), PARTS_SUFFIX))
        for local in (os.path.join(where, name) for name in sorted(files)):
            name = os.path.relpath(local, folder).replace(os.sep, "/")
            size = os.path.getsize(local)
            if size < cut.whole:
                out.append(Piece(local, name, 0, size))
                continue
            count = -(-size // cut.part)
            if count > PARTS_LIMIT:
                die("%s needs %d parts; the runtime reads at most %d" % (name, count, PARTS_LIMIT))
            for k in range(count):
                start = k * cut.part
                out.append(Piece(local, "%s%s/%d" % (name, PARTS_SUFFIX, k), start,
                                 min(cut.part, size - start)))
    return sorted(out, key=lambda piece: piece.size)


class Transfer:
    """The copy of many files with one count of bytes. A connection that
    breaks is opened again, and the file goes on where it stopped."""

    def __init__(self, card, total, full):
        self.card = card
        self.total = total
        self.full = full
        self.done = 0
        self.began = time.time()

    def send(self, piece, dest, called):
        for left in reversed(range(TRIES)):
            try:
                self.done += self.card.put(piece.local, dest, self.full, piece.start, piece.size,
                                           self.done, self.total)
                return
            except (OSError, EOFError, error_temp) as e:
                if not left or not self.card.resumes:
                    die("%s: %s; run again to resume (finished files are skipped)" % (called, e))
                say("  connection problem (%s); reconnecting to resume" % e)
            time.sleep(PAUSE)
            self.card.reconnect()


def send_all(card, folder, found, full):
    transfer = Transfer(card, sum(p.size for p in found), full)
    for piece in found:
        transfer.send(piece, "%s/%s" % (folder, piece.name), piece.name)
    return transfer


# --- the game data ---------------------------------------------------------------

def push_base(card, prof, dest, full, pack, cut, repo):
    """The RomFS beside the profile's exefs to the folder `dest` on the card,
    or as a pack beside that folder. repo: the checkout with the packer."""
    src = beside_exefs(prof, "romfs")
    if not os.path.isdir(src):
        die("no romfs folder next to the profile's exefs (%s)" % src)
    count = entries(src)
    if count > FOLDER_LIMIT and not pack:
        say("RomFS: %d files and empty folders, more than the %d a RomFS folder on the card "
            "can hold: packed" % (count, FOLDER_LIMIT))
        pack = True
    if pack:
        copy = push_packed(card, src, dest, full, repo)
    else:
        copy = push_folder(card, src, dest, full, cut)
    say("RomFS done: %.2f GiB in %d min" % (copy.total / 2**30, (time.time() - copy.began) / 60))


def entries(folder):
    """How many files and empty folders the runtime would find."""
    count = 0
    for where, folders, files in os.walk(folder):
        empty = not folders and not files and where != folder
        count += len(files) + empty
    return count


def push_folder(card, src, dest, full, cut):
    found = pieces(src, cut)
    packed = dest + ROMFS_PACK_SUFFIX
    if card.is_dir(packed):
        say("  removing the packed RomFS %s (the folder replaces it)" % packed)
        card.remove_tree(packed)
    put_expected(card, src, dest)
    total = sum(p.size for p in found)
    parts = sum(PARTS_SUFFIX + "/" in p.name for p in found)
    say("RomFS -> %s on %s (%d files%s, %.2f GiB)" % (
        dest, card.label, len(found), ", %d of them parts of big files" % parts if parts else "",
        total / 2**30))
    return send_all(card, dest, found, full)


def expected_text(folder):
    """The list beside the folder (include/o2n/romfs_expect.h): how many
    files, a file in parts being one, and how many bytes."""
    sizes = [os.path.getsize(os.path.join(where, name))
             for where, _, files in os.walk(folder) for name in files]
    return ("# PKP2NX: what the romfs folder beside this file should hold\n"
            "files %d\nbytes %d\n" % (len(sizes), sum(sizes)))


def put_expected(card, src, dest):
    f = tempfile.NamedTemporaryFile("w", prefix="o2n-expect-", newline="\n", delete=False)
    try:
        with f:
            f.write(expected_text(src))
        card.put(f.name, dest + EXPECT_SUFFIX, full=True, quiet=True)
    finally:
        os.remove(f.name)


def push_packed(card, src, dest, full, repo):
    """Packs the folder on this computer, beside itself, and copies the pack.
    The card never holds an index that does not describe its parts."""
    packer = romfs_packer(repo)
    local = os.path.join(os.path.dirname(os.path.normpath(src)), "romfs" + ROMFS_PACK_SUFFIX)
    try:
        sizes, new = packer.Pack(local, log=say).update(src)
    except (packer.Error, OSError) as e:
        die("packing %s: %s" % (src, e))
    if not new:
        say("romfs pack: %s is up to date" % local)

    packed = dest + ROMFS_PACK_SUFFIX
    index, card_index = os.path.join(local, "index"), packed + "/index"
    if card.exists(card_index) and \
            not card.same(index, 0, os.path.getsize(index), card_index, True):
        card.remove(card_index)
    total = sum(sizes)
    say("RomFS -> %s on %s (packed: %d part%s, %.2f GiB)" % (
        packed, card.label, len(sizes), "s" if len(sizes) != 1 else "", total / 2**30))
    transfer = Transfer(card, total, full)
    for k, size in enumerate(sizes):
        transfer.send(Piece(os.path.join(local, str(k)), str(k), 0, size),
                      "%s/%d" % (packed, k), "part %d" % k)
    for name in card.list(packed):
        if name.isdigit() and int(name) >= len(sizes):  # of a pack that was larger
            card.remove("%s/%s" % (packed, name))
    card.put(index, card_index, full=True)

    # The pack is whole now; the folder form is not needed any more.
    if card.is_dir(dest):
        say("  removing the RomFS folder %s (the pack replaces it)" % dest)
        card.remove_tree(dest)
    if card.exists(dest + EXPECT_SUFFIX):
        card.remove(dest + EXPECT_SUFFIX)
    return transfer


def romfs_packer(repo):
    """tools/host/o2n_romfs_pack.py as a module."""
    tools = os.path.join(repo, "tools", "host")
    if tools not in sys.path:
        sys.path.insert(0, tools)
    import o2n_romfs_pack
    return o2n_romfs_pack


# --- add-on content (DLC) ----------------------------------------------------------

def program_id(exefs):
    """The game's program ID from main.npdm (its ACI0 part), or None."""
    try:
        with open(os.path.join(exefs, "main.npdm"), "rb") as f:
            npdm = f.read(1 << 16)
    except OSError:
        return None
    if npdm[:4] != b"META" or len(npdm) < 0x80:
        return None
    aci0 = npdm[int.from_bytes(npdm[0x70:0x74], "little"):][:0x18]
    if len(aci0) < 0x18 or aci0[:4] != b"ACI0":
        return None
    return int.from_bytes(aci0[0x10:], "little")


def addons(exefs, game, cut):
    """The game's add-on content beside the dump: [(ID, folder on the card,
    Pieces)], where `game` is the game's folder on the card. It lies in
    aoc/<ID>/romfs next to the exefs folder or one or two folders further up;
    the IDs of a game's add-ons are its program ID + 0x1000 and the 4095
    after it."""
    exefs = os.path.normpath(os.path.expanduser(exefs))
    game_id = program_id(exefs)
    if game_id is None:
        return []
    found, place = {}, exefs
    for _ in range(3):
        place = os.path.dirname(place)
        top = os.path.join(place, "aoc")
        for name in sorted(os.listdir(top)) if os.path.isdir(top) else []:
            romfs = os.path.join(top, name, "romfs")
            if re.fullmatch("[0-9A-Fa-f]{16}", name) and name.lower() not in found and \
                    int(name, 16) & ~0xFFF == game_id + 0x1000 and os.path.isdir(romfs):
                found[name.lower()] = pieces(romfs, cut)
    return [(key, "%s/aoc/%s/romfs" % (game, key), found[key]) for key in found]


def push_addons(card, found, full):
    """Copies what addons() found, only what differs. How many there are."""
    for key, dest, parts in found:
        say("DLC %s -> %s on %s (%d files, %.2f MiB)" % (
            key, dest, card.label, len(parts), sum(p.size for p in parts) / 2**20))
        send_all(card, dest, parts, full)
    return len(found)
