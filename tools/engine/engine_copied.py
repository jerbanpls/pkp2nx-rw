# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The record of what went to the SD card, games/<folder>/copied.json: what
each part was when it was copied, compared with what it is now. It knows the
copies made through the engine, not the card itself."""
import contextlib
import hashlib
import io
import json
import os
import re
import time

import engine_core as core
import engine_profiles as profiles
import engine_work as work

COPIED_NAME = "copied.json"
# Each part and its name for the player, in the order shown.
COPY_TITLES = {"title": "Title (NSP)", "code": "Game Code", "ini": "Game Profile",
               "romfs": "Game Data", "pack": "Shader Pack", "movies": "Movie Pack"}
COPY_PARTS = tuple(COPY_TITLES)
CARD_ID_NAME = "card-id"  # in the app's folder on the card: which card the record is for
_KEEP = object()


# --- the file ---------------------------------------------------------------------

def copied_path(folder):
    return os.path.join(profiles.profile_dir(folder), COPIED_NAME)


def read_copied_doc(folder):
    doc = core.read_json(copied_path(folder))
    return doc if isinstance(doc, dict) else {}


def read_copied(folder):
    """{part: {stamp, time, bytes, ...}}"""
    parts = read_copied_doc(folder).get("parts")
    return parts if isinstance(parts, dict) else {}


def save_copied(folder, parts, card, removed_title=_KEEP):
    """removed_title is the title's record from before its file was removed on
    the card, so that copying the same title again asks for no reinstall. Not
    given: the one recorded stays. None: it is dropped."""
    path = copied_path(folder)
    if removed_title is _KEEP:
        removed_title = read_copied_doc(folder).get("removed_title")
    doc = {"parts": parts}
    if card:
        doc["card"] = card
    if "title" not in parts and isinstance(removed_title, dict):
        doc["removed_title"] = removed_title
    core.write_json(path, doc, indent=1, sort_keys=True)


def _recorded_card(folder):
    return read_copied_doc(folder).get("card")


def write_copied(folder, now, parts, extra=None):
    """Records `parts` as copied, as they are in `now`."""
    record = read_copied(folder)
    if "code" in parts and "romfs" not in parts:
        _settle_romfs(folder, record, now, core.sdftp().MODULES, code_goes=True)
    when = int(time.time())
    for part in parts:
        stamp = now.get(part)
        if stamp is None:
            continue
        record[part] = {"stamp": stamp, "time": when, "bytes": part_bytes(part, stamp),
                        **(extra or {}).get(part, {})}
    save_copied(folder, record, _recorded_card(folder))


def pack_waits(folder, stamp):
    """Notes that the pack as it is here did not go: the console keeps its own
    for now, and nothing is left to do here until one of them changes."""
    record = read_copied(folder)
    record["pack"] = {**(record.get("pack") or {}), "waits": stamp}
    save_copied(folder, record, _recorded_card(folder))


def drop_copied(folder, parts, keep_title=True):
    """Takes parts off the record. keep_title False is an uninstall: the
    installed title is deleted too, so the next copy asks for an install."""
    record = read_copied(folder)
    if keep_title and not any(part in record for part in parts):
        return
    title = _KEEP if keep_title else None
    if keep_title and "title" in parts:
        gone = record.get("title")
        if gone is None or isinstance(gone, dict):
            title = gone
    for part in parts:
        record.pop(part, None)
    save_copied(folder, record, _recorded_card(folder), title)


# --- which card -------------------------------------------------------------------

def _card_id_path(sd):
    return "%s/%s" % (sd.ROOT, CARD_ID_NAME)


def read_card_id(sd, card):
    """The card's ID, or None when it never got one."""
    data = card.read(_card_id_path(sd))
    text = data.decode("ascii", "replace").strip() if data else ""
    return text if re.fullmatch(r"[0-9a-f]{32}", text) else None


def card_id(sd, card):
    """The card's ID, made and written at its first copy."""
    found = read_card_id(sd, card)
    if found:
        return found
    made = os.urandom(16).hex()
    card.put_bytes(("%s\n" % made).encode(), _card_id_path(sd))
    return made


def same_card(folder, cid):
    """False when the record is another card's: it then starts over. A record
    from before card IDs counts as this card's."""
    recorded = _recorded_card(folder)
    if not recorded:
        save_copied(folder, read_copied(folder), cid)
    elif recorded != cid:
        save_copied(folder, {}, cid, None)
        return False
    return True


def record_is_cards(folder, cid):
    recorded = _recorded_card(folder)
    return not recorded or (cid is not None and cid == recorded)


# --- what is here now -----------------------------------------------------------

def as_saved(stamp):
    """A stamp as it reads back from the record (JSON has no tuples)."""
    return None if stamp is None else json.loads(json.dumps(stamp))


def game_ini_hash(folder):
    """The hash of the game.ini a push would write (sdftp.py ini_text)."""
    sd = core.sdftp()
    try:
        with contextlib.redirect_stdout(io.StringIO()):
            text = sd.ini_text(profiles.profile_dir(folder))[1]
    except BaseException:  # a profile it refuses, with SystemExit
        return None
    return hashlib.sha1(text).hexdigest()


def _code_now(info, sd, exefs):
    """The files push copies (sdftp MODULES), others are not the game's code."""
    found = sorted([name] + (work.file_stamp(os.path.join(exefs, name)) or [])
                   for name in os.listdir(exefs) if name in sd.MODULES)
    # Each version has its own folder on the card: another one chosen is not
    # there, even with the same sizes and dates.
    if info["several_versions"]:
        found.insert(0, ["version", info["version"]])
    return found


def _romfs_now(info, folder, sd, exefs, romfs):
    """[folder, add-ons, tree_stamp of the folder, version]"""
    units = sd.aoc_units_for(exefs, folder)
    addons = [[aid, [[rel, work.file_stamp(path)] for path, rel, _offset, _size in files]]
              for aid, _dest, _src, files in units or []]
    # The version, as for the code: each has its own folder on the card.
    return [romfs, addons, work.tree_stamp(romfs),
            info["version"] if info["several_versions"] else None]


def _pack_now(info, sd):
    pack = profiles.local_path(info, "shader_pack")
    if not (pack and os.path.isfile(pack)):
        return None
    pack_abs = os.path.abspath(pack)
    home = os.path.dirname(pack_abs)

    def beside(name):
        return os.path.join(home, name)

    files = list(sd.pack_parts(pack)) + [beside(sd.PACK_FIX_NAME), beside(sd.SBUF_NAME)]
    # Listed only when there, so records from before this table stay equal.
    table = beside(sd.GSFOLD_NAME)
    if os.path.isfile(table):
        files.append(table)
    return [pack_abs] + [work.file_stamp(path) for path in files]


def _movies_now(info):
    movies = profiles.local_path(info, "movie_pack")
    if movies and os.path.isfile(movies):
        return [os.path.abspath(movies), work.file_stamp(movies)]
    return None


def copy_now(info, folder):
    """{part: stamp as a push would copy it now, None: nothing to copy}"""
    sd = core.sdftp()
    exefs, romfs, _modules = profiles.dump_paths(info)
    # A dump of another update is not copied: for the record it is not there.
    have_dump = bool(info["local"].get("exefs")) and os.path.isdir(exefs) and \
        not profiles.dump_wrong(info)
    now = {
        "title": work.file_stamp(profiles.nsp_path(info)),
        "code": _code_now(info, sd, exefs) if have_dump else None,
    }
    addons_and_romfs = _romfs_now(info, folder, sd, exefs, romfs) if have_dump else None
    now["ini"] = game_ini_hash(folder)
    now["romfs"] = addons_and_romfs if os.path.isdir(romfs) else None
    now["pack"] = _pack_now(info, sd)
    now["movies"] = _movies_now(info)
    return now


def title_icon(info):
    """The icon built into the title, from pack-game.py's <name>.nsp.json."""
    record = core.read_json(profiles.nsp_path(info) + ".json")
    return record.get("icon") if isinstance(record, dict) else None


def title_installable(folder):
    """Whether the title was copied with its receipt, so that the console's
    settings app can install it. Not so for copies by apps before 1.15."""
    title = read_copied(folder).get("title")
    return isinstance(title, dict) and title.get("receipt") is True


def _sizes(pid, stamp):
    if pid == "title":
        return int(stamp[0])
    if pid == "ini":
        return 0
    if pid == "code":
        return sum(int(entry[1]) for entry in stamp if len(entry) == 3 and entry[0] != "version")
    if pid == "pack":
        return sum(int(entry[0]) for entry in stamp[1:] if entry)
    if pid == "movies":
        return int(stamp[1][0])
    if pid == "romfs":
        path, addons = _romfs_place(stamp)
        tree = stamp[2] if stamp[2:] and not isinstance(stamp, str) else work.tree_stamp(path)
        files = (found for _aid, listed in addons for _rel, found in listed if found)
        return tree[1] + sum(int(found[0]) for found in files)
    return None


def part_bytes(pid, stamp):
    """The bytes a part copies, or None when its stamp does not tell."""
    try:
        return _sizes(pid, stamp)
    except (TypeError, ValueError, IndexError, KeyError):
        return None


# --- the comparison -----------------------------------------------------------------

def copied_code_stamp(stamp, modules, folder):
    """A recorded game code stamp as one made now would list it: records from
    before still hold other files, and a version by an older number."""
    if not isinstance(stamp, list):
        return stamp
    pm = core.profile_mod()
    kept = []
    for entry in stamp:
        if not (isinstance(entry, list) and entry):
            continue
        if entry[0] == "version" and len(entry) == 2:
            number = pm.known_version(profiles.profile_dir(folder), entry[1])
            kept.append(["version", number])
        elif entry[0] == "version" or entry[0] in modules:
            kept.append(entry)
    return kept


def _romfs_place(stamp):
    """[folder, add-ons] of a game data stamp. One from before the folder's
    files were in it is just that, or the bare folder when there are no add-ons."""
    return [stamp, []] if isinstance(stamp, str) else stamp[:2]


def _settle_romfs(folder, record, now, modules, code_goes=False):
    """A game data record from before its files were in it says only where they
    were. While the game code is the one that was copied, so is the game data:
    the record gets the files as they are now, and nobody has to copy again.
    code_goes: the code's record is about to be replaced. With other code this
    was the last sign of other game data, so the record then fits nothing.
    Returns whether the record changed."""
    old, current = record.get("romfs"), as_saved(now.get("romfs"))
    stamp = old.get("stamp") if isinstance(old, dict) else None
    if not (isinstance(stamp, str) or isinstance(stamp, list) and len(stamp) == 2):
        return False
    place, code = _romfs_place(stamp), record.get("code")
    same_code = not isinstance(code, dict) or \
        copied_code_stamp(code.get("stamp"), modules, folder) == as_saved(now.get("code"))
    if same_code and current is not None and _romfs_place(current) == place:
        old["stamp"] = current
    elif code_goes and not same_code:
        old["stamp"] = place + [None, None]
    else:
        return False
    return True


def movie_pack_chosen(info):
    """Chosen, whether or not its file is there."""
    return bool(((info or {}).get("local") or {}).get("movie_pack"))


def _status(info, folder, pid, current, old, modules):
    """never, changed, copied, waiting (the console keeps its own for now),
    missing (nothing to copy yet), removed (to take off the card); None: not a
    part of the game yet."""
    recorded = isinstance(old, dict)
    if current is None:
        if pid == "movies" and recorded:
            # Chosen with its file gone from this PC: the console keeps its
            # copy. None chosen any more: it comes off the card.
            return "missing" if movie_pack_chosen(info) else "removed"
        return None if pid in ("pack", "movies") else "missing"
    if not recorded:
        return "never"
    stamp = old.get("stamp")
    if pid == "code":
        stamp = copied_code_stamp(stamp, modules, folder)
    if stamp == current:
        return "copied"
    return "waiting" if old.get("waits") == current else "changed"


def copy_state(info, folder, now=None):
    """[{id, title, status, time, bytes}] for the parts of a game."""
    if now is None:
        now = copy_now(info, folder)
    record = read_copied(folder)
    modules = core.sdftp().MODULES
    parts, completed = [], _settle_romfs(folder, record, now, modules)
    for pid in COPY_PARTS:
        current, old = as_saved(now.get(pid)), record.get(pid)
        status = _status(info, folder, pid, current, old, modules)
        if status is None:
            continue
        entry = old if isinstance(old, dict) else {}
        size = entry.get("bytes")
        if status == "copied" and size is None:
            # A record from before sizes: what is here is what was copied.
            size = part_bytes(pid, current)
            if size is not None:
                old["bytes"] = size
                completed = True
        parts.append({"id": pid, "title": COPY_TITLES[pid], "status": status,
                      "time": entry.get("time"),
                      "bytes": size if status in ("copied", "changed", "waiting") else None})
    if completed:
        save_copied(folder, record, _recorded_card(folder))
    return parts


def card_bytes(parts):
    """[bytes the copies put on the console, whether every one is known]"""
    sizes = [p["bytes"] for p in parts if p["status"] in ("copied", "changed", "waiting")]
    return [sum(size or 0 for size in sizes), None not in sizes]


# --- what the console has ---------------------------------------------------------

def copied_dump(info):
    """The dump of a copy, kept with the pack's and movie pack's records; None
    when it cannot be read now."""
    try:
        return as_saved(work.dump_stamp(info))
    except Exception:
        return None


def on_console(folder, part, info=None):
    """Whether the part was copied to the console; with info, and a record
    that names its dump, for this dump."""
    entry = read_copied(folder).get(part)
    if not isinstance(entry, dict):
        return False
    if info is None or entry.get("dump") is None:
        return True
    return entry["dump"] == copied_dump(info)


def movies_kept_on_console(info, folder):
    """The chosen movie pack's file is gone from this PC, but the console has
    the copy made before."""
    pack = profiles.local_path(info, "movie_pack")
    if not pack or os.path.isfile(pack):
        return False
    return on_console(folder, "movies", info)
