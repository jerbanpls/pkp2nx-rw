# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Deletes a game, or parts of it, from the card. The settings app does the
same with the same parts, order and guard (include/o2n/remove.h)."""
import functools
import re

from card_core import CardError
from sdftp_common import (DRAWDUMP_NAME, EXPECT_SUFFIX, GSFOLD_NAME, MODULE_DIR, MOVIES_NAME,
                          PACK_FIX_NAME, PACK_NAME, PACK_PART_FMT, PACK_PARTS, RECEIPT_SUFFIX,
                          ROMFS_PACK_SUFFIX, SBUF_NAME, WARM_NAME, die)

TITLES = {"romfs": "Game data", "code": "Game code", "pack": "Shader pack",
          "fix": "Shader fix pack", "movies": "Movie pack", "logs": "Logs",
          "settings": "Settings", "title": "Title (NSP)", "all": "Uninstall game"}
PARTS = tuple(p for p in TITLES if p != "all")  # in the order they go
TITLE_NOTE = "The title is still on the console: delete it in System Settings > Data Management."

# Per part: what lies in each update's folder, what lies in the game's folder.
# Files that are copied may also have left a <name>.part.
# The note of what a RomFS should hold goes last: until then a folder that is
# half gone does not count as whole. What a cut save of the settings left goes
# before them: alone, the console would take it for the settings.
IN_UPDATES = {"romfs": ["romfs", "romfs" + ROMFS_PACK_SUFFIX, "romfs" + EXPECT_SUFFIX + ".part",
                        "romfs" + EXPECT_SUFFIX], "code": ["exefs"]}
IN_GAME = {"romfs": ["aoc"], "code": [MODULE_DIR], "logs": ["logs", DRAWDUMP_NAME],
           "settings": ["settings.ini.new"]}
COPIED = {"pack": [PACK_NAME, *(PACK_PART_FMT % n for n in range(1, PACK_PARTS)), PACK_FIX_NAME,
                   SBUF_NAME, GSFOLD_NAME, WARM_NAME],
          "fix": [PACK_FIX_NAME], "movies": [MOVIES_NAME], "settings": ["settings.ini"]}


def update_folders(card, game):
    """Every update's folder of a game on the card, parked ones too."""
    top = [n for n in card.list(game) if n == "base" or n.startswith("base.off")]
    return ["%s/%s" % (game, n) for n in top + ["updates/" + n
                                                for n in card.list(game + "/updates")]]


def rm_targets(card, folder, title, parts):
    """[(part, path)] of what is on the card of these parts, in the order it
    goes. A file that belongs to two parts comes once."""
    game = "%s/games/%s" % (card.home, folder)
    install = card.home + "/install"
    found = {}
    listed = functools.cache(card.list)  # over USB each look takes its time

    def look(part, where, names, copied=False):
        """Notes which of the names are in the folder `where`."""
        there = listed(where) if names else ()
        for name in names:
            for n in (name, name + ".part") if copied else (name,):
                if n in there:
                    found.setdefault("%s/%s" % (where, n), part)

    titles = [title + ".nsp", title + RECEIPT_SUFFIX] if title else []
    if "all" in parts:
        look("all", install, titles, True)
        look("all", card.home + "/games", [folder])
    else:
        updates = update_folders(card, game) if {"romfs", "code"} & set(parts) else []
        for part in (p for p in PARTS if p in parts):
            for update in updates:
                look(part, update, IN_UPDATES.get(part, ()))
            look(part, game, IN_GAME.get(part, ()))
            look(part, game, COPIED.get(part, ()), True)
            if part == "title":
                look(part, install, titles, True)
    return [(part, path) for path, part in found.items()]


def rm_allowed(home, folder, title, path):
    """The guard before anything is deleted: only the game's folder, what is
    in it by a plain path, and the game's title file with its receipt."""
    def name_ok(name, form):
        return bool(name) and name not in (".", "..") and \
            re.fullmatch(form, name, re.ASCII) is not None

    if not name_ok(folder, r"[\w.-]{1,64}"):
        return False
    game = "%s/games/%s" % (home, folder)
    if path == game:
        return True
    if path.startswith(game + "/"):
        return not {"", ".", ".."} & set(path[len(game) + 1:].split("/"))
    installs = ["%s/install/%s%s%s" % (home, title, ending, part)
                for ending in (".nsp", RECEIPT_SUFFIX) for part in ("", ".part")]
    return name_ok(title, r"[\w .()-]+") and path in installs


def remove_game(card, folder, title, parts, dry=False, done=None):
    """Deletes the parts and returns what they were, as rm_targets; dry only
    looks. CardError for the first file that does not go; what is left goes
    with the next run. done(path) after each file and folder."""
    targets = rm_targets(card, folder, title, parts)
    for _, path in targets:
        if not rm_allowed(card.home, folder, title, path):
            raise CardError("%s: not a file of this game" % path)
    if dry:
        return targets
    for _, path in targets:
        card.remove_tree(path, done)
    if any(part in IN_UPDATES for part, _ in targets):
        game = "%s/games/%s" % (card.home, folder)
        remove_empty(card, update_folders(card, game))
        if card.exists(game + "/updates"):
            remove_empty(card, [game + "/updates"])
    return targets


def remove_empty(card, folders):
    for folder in folders:
        if not card.list(folder):
            card.rmdir(folder)


def parts_from(words):
    """The parts named on a command line, by spaces or commas."""
    parts = ",".join(words).split(",")
    for part in parts:
        if part not in TITLES:
            die("%s: a part is one of %s, or all" % (part, " ".join(PARTS)))
    if len(parts) > 1 and "all" in parts:
        die("all is every part, so no other part can stand beside it")
    return parts
