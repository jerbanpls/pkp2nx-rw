# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Choosing a game's files on this computer: the dump (dump-root), the other
paths of local.ini (set-local) and those of another checkout (adopt-local)."""
import os
import re
import shutil

import engine_copied as copied_record
import engine_core as core
import engine_profiles as profiles
import engine_work as work


def _has_npdm(exefs):
    return os.path.isfile(os.path.join(exefs, "main.npdm"))


def _whole(folder):
    """An exefs with main.npdm, and its romfs beside it."""
    return _has_npdm(os.path.join(folder, "exefs")) and \
        os.path.isdir(os.path.join(folder, "romfs"))


def dump_folders(root):
    """[(version, folder)]: base/ as 0, then updates/<n>/ by number."""
    updates = os.path.join(root, "updates")
    try:
        numbered = sorted((int(name), os.path.join(updates, name))
                          for name in os.listdir(updates) if name.isdigit())
    except OSError:
        numbered = []
    return [(0, os.path.join(root, "base"))] + numbered


# --- reading the picked folder -------------------------------------------------

def _candidate(info, exefs, version=None, as_version=None):
    good, detail = profiles.exefs_check(info, exefs, as_version)
    return {"version": version, "exefs": exefs, "ok": good, "detail": detail}


def _find_root(picked):
    """(dump folder, the one version's exefs that was picked or None)."""
    root = profiles.dump_root(picked)
    if root:
        return root, picked
    above, leaf = os.path.split(picked)
    if leaf.isdigit() and os.path.basename(above) == "updates":
        return os.path.dirname(above), os.path.join(picked, "exefs")
    if leaf == "base":
        return above, os.path.join(picked, "exefs")
    return (above if leaf == "updates" else picked), None


def _version_in(info, root):
    """A candidate for each version in the dump folder."""
    made = info["versions"] if info else []
    several = bool(info and info["several_versions"])
    for number, place in dump_folders(root):
        exefs = os.path.join(place, "exefs")
        if several:
            # By the code, when it is one of the profile's.
            known = core.profile_mod().matching_version(profiles.profile_dir(info["folder"]), exefs)
            number = number if known is None else known
        # A version of the profile is listed as soon as its exefs is there,
        # so that the checks can say what it lacks.
        if not (number in made and os.path.isdir(exefs)) and not _whole(place):
            continue
        if made and number not in made:
            name = profiles.version_name(number, info)
            yield {"version": number, "exefs": exefs, "ok": False,
                   "detail": "%s; the profile is made for %s.%s" % (
                       name[0].upper() + name[1:], profiles.made_for(info),
                       profiles.too_new(info, number))}
        else:
            yield _candidate(info, exefs, number, number if several else None)


def scan_dump(info, path):
    """(dump folder, candidates, picked exefs) for a folder picked as the
    dump. A candidate is {version, exefs, ok, detail}; an exefs made by hand
    elsewhere is the only one, without a version. The third value is set when
    one version's own folder was picked."""
    picked = core.full(path).rstrip("/\\") or path
    if _has_npdm(picked) and not profiles.dump_root(picked):
        return picked, [_candidate(info, picked)], None
    root, named = _find_root(picked)
    if _whole(root):  # exefs and romfs right in it: one dump
        return root, [_candidate(info, os.path.join(root, "exefs"))], None
    return root, list(_version_in(info, root)), named


def dump_choices(info):
    """For a profile of several versions, [{version, exefs}] of each one the
    chosen dump's folder holds."""
    root = profiles.dump_root(info["local"].get("exefs") or "")
    if not (root and info["several_versions"]):
        return []
    pm = core.profile_mod()
    place = profiles.profile_dir(info["folder"])
    current = core.full(info["local"]["exefs"])
    found = {}
    for _number, folder in dump_folders(root):
        if not _whole(folder):
            continue
        exefs = os.path.join(folder, "exefs")
        version = pm.matching_version(place, exefs)
        # When two folders hold a version, the one in use is offered.
        if version is None or (version in found and os.path.abspath(exefs) != current):
            continue
        if pm.dump_mismatch(place, exefs, version) is None:
            found[version] = {"version": version, "exefs": exefs}
    return [found[v] for v in sorted(found)]


# --- dump-root -------------------------------------------------------------------

def _pick(info, candidates, named):
    """The candidate to take, or None."""
    good = [c for c in candidates if c["ok"]]
    if not info["several_versions"]:
        return good[0] if len(good) == 1 else None
    if named:  # that version or an error
        chosen = next((c for c in candidates
                       if os.path.abspath(c["exefs"]) == os.path.abspath(named)), None)
        if chosen is None:
            raise core.Failure("bad_dump", profiles.exefs_check(info, named)[1])
        if not chosen["ok"]:
            raise core.Failure("bad_dump", chosen["detail"])
        return chosen
    if not good:
        return None
    # Keep the version in use when the folder still offers it, else the newest.
    current = core.full(info["local"].get("exefs") or "")
    same = next((c for c in good if os.path.abspath(c["exefs"]) == current), None)
    return same or max(good, key=lambda c: -1 if c["version"] is None else c["version"])


def _refusal(info, root, candidates):
    """Why nothing in the folder could be taken."""
    good = [c for c in candidates if c["ok"]]
    listed = good if len(good) > 1 else candidates
    held = core.listing(profiles.version_name(c["version"], info) for c in listed
                        if c["version"] is not None)
    wanted_for = profiles.made_for(info)
    if len(good) > 1:  # only when the profile's version cannot be read
        return core.Failure("several_versions", "%s holds %s; the profile does not say which "
                            "one it is made for." % (root, held),
                            "Set version in the game's profile.ini.")
    if not candidates:
        return core.Failure("no_dump", "%s holds no dump." % root,
                            "Choose the folder with your .nup file, or with base and updates in it.")
    fitting = [c for c in candidates if not info["versions"] or c["version"] is None or
               c["version"] in info["versions"]]
    if fitting:
        return core.Failure("bad_dump", fitting[-1]["detail"])
    newer = profiles.too_new(info, *(c["version"] for c in candidates))
    return core.Failure("no_version", "%s holds %s; the profile is made for %s.%s" % (
        root, held, wanted_for, newer), "Choose a dump of %s, or extract it from a NUP." % wanted_for)


def _nups_in(folder):
    """The NUPs right in a folder, the newest first."""
    found = [e for e in os.scandir(folder)
             if e.name.lower().endswith(".nup") and not e.name.startswith(".") and e.is_file()]
    return [{"path": e.path, "bytes": e.stat().st_size}
            for e in sorted(found, key=lambda e: (-e.stat().st_mtime, e.name))]


def cmd_dump_root(args):
    core.usage(args, 2, "usage: dump-root <folder> <dump folder>")
    folder = args[0]
    info = profiles.game_info(folder)
    path = os.path.expanduser(args[1])
    if os.path.isfile(path):
        raise core.Failure("no_dump", profiles.exefs_check(info, path)[1])
    if not os.path.isdir(path):
        raise core.Failure("no_dump", core.not_there(path, "choose it again"))
    root, candidates, named = scan_dump(info, path)
    chosen = _pick(info, candidates, named)
    packed = [] if chosen or candidates else _nups_in(path)
    if packed:  # for the app to offer unpacking (1.15)
        return {"packed": packed}
    if chosen is None:
        raise _refusal(info, root, candidates)
    cmd_set_local([folder, "exefs=" + chosen["exefs"]])
    return {"root": root, "exefs": chosen["exefs"], "version": chosen["version"],
            "candidates": candidates}


def cmd_new_game(_args):
    """Still answered for older front ends."""
    raise core.Failure(
        "gone", "You can no longer add a game here: every game needs its own patches, made by hand "
        "for it, so only games with a profile in the list can be made.",
        "Pick a game from the list (docs/profile.md has how a profile is made).")


# --- local.ini --------------------------------------------------------------------

def _local_value(pm, key, value):
    """What local.ini gets for `key`; "" takes the line out."""
    if key == "handheld_clocks":
        if value and value not in pm.CLOCKS:
            raise core.Failure("bad_value",
                               "handheld_clocks must be %s" % " or ".join(pm.CLOCKS))
        return "" if value == pm.CLOCKS[0] else value  # the default needs no line
    if key in pm.MOVIE_DEFAULTS:
        problem = value and pm.movie_problem(key, value)
        if problem:
            raise core.Failure("bad_value", problem)
        return "" if value == pm.MOVIE_DEFAULTS[key] else value
    if key == "icon" and value == profiles.NO_ICON_CHOSEN:
        return value
    value = pm.user_path(value)
    return os.path.abspath(value) if value else ""


def _requested(pm, pairs):
    wanted = {}
    for pair in pairs:
        key, separator, value = pair.partition("=")
        if not separator:
            raise core.Failure("usage", "%r is not key=value" % pair)
        if key not in pm.LOCAL_KEYS:
            raise core.Failure("bad_key", "%s is not a local.ini key (%s)" %
                               (key, ", ".join(pm.LOCAL_KEYS)))
        if "\n" in value or "\r" in value:
            raise core.Failure("bad_value", "a value cannot hold a line break")
        wanted[key] = _local_value(pm, key, value)
    return wanted


PLAIN_PACK, SMALL_PACK = b"O2NSHPK1", b"PKPSHPK2"  # include/o2n/nvn_pack.h
PACKS = {"shader_pack": ((PLAIN_PACK, SMALL_PACK), "a shader pack"),
         "movie_pack": ((b"O2NROVL1",), "a movie pack")}


def _check_pack(key, path):
    """Any file can be chosen in the dialog; only a pack may be kept."""
    magics, what = PACKS[key]
    if not path or not os.path.isfile(path):
        return  # none, or on a drive that is not connected now
    try:
        with open(path, "rb") as f:
            head = f.read(len(magics[0]))
    except OSError as e:
        raise core.Failure("bad_pack", "cannot read %s (%s)" % (path, e.strerror))
    if head not in magics:
        raise core.Failure("bad_pack", "%s is not %s." % (os.path.basename(path), what),
                           "Choose the .pack file that PKP2NX built.")


def _check_icon(path):
    """make game's own rule (pack-game.py), told now and not at the build."""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as e:
        raise core.Failure("bad_icon", "cannot read %s (%s)" % (path, e.strerror))
    problem = core.pack_game().icon_problem(data)
    if problem:
        raise core.Failure("bad_icon", "%s: %s" % (path, problem),
                           "The icon must be a 256x256 baseline JPEG of at most 128 KiB; an "
                           "image editor exports one (not progressive).")


def _swap_packs(pm, folder, place, wanted):
    """A profile of several versions keeps each version's packs with it. Adds
    the new version's packs to `wanted`; returns what to keep for the old."""
    before, after = pm.local_version(place), pm.version_for(place, wanted["exefs"])
    if before == after:
        return None
    keys = profiles.read_keys(place)[0]
    returning = work.read_kept(folder, after)
    leaving = {key: keys[key] for key in work.PACK_KEYS if keys.get(key)}
    for key in work.PACK_KEYS:
        wanted.setdefault(key, returning.get(key, ""))
    return before, leaving, after


def _edit_lines(lines, key, value):
    """Sets one key in the file's lines: on its first line (other lines of it
    go), else on the template's commented line, else at the end."""
    def matching(pattern):
        return [i for i, line in enumerate(lines)
                if line is not None and re.match(pattern % key, line)]

    used = matching(r"\s*%s\s*=")
    example = matching(r"#\s*%s\s*=")
    text = "%s = %s" % (key, value) if value else "# %s = " % key
    if used:
        for extra in used[1:]:
            lines[extra] = None
        lines[used[0]] = text
    elif value and example:
        lines[example[-1]] = text
    elif value:
        lines.append(text)


def _rewrite_local(pm, path, wanted):
    source = path if os.path.isfile(path) else pm.TEMPLATE
    try:
        with open(source, encoding="utf-8") as f:
            lines = f.read().splitlines()
    except OSError as e:
        raise core.Failure("no_template", "cannot read %s (%s)" % (e.filename, e.strerror))
    for key, value in wanted.items():
        _edit_lines(lines, key, value)
    core.replace_text(path, "".join(line + "\n" for line in lines if line is not None) or "\n")


def cmd_set_local(args):
    if len(args) < 2:
        raise core.Failure("usage", "usage: set-local <folder> key=value ...")
    wanted = _requested(core.profile_mod(), args[1:])
    for key in PACKS:
        _check_pack(key, wanted.get(key))
    return _set_local(args[0], wanted)


def _set_local(folder, wanted):
    place = profiles.profile_dir(folder)
    pm = core.profile_mod()
    if wanted.get("icon") not in (None, "", profiles.NO_ICON_CHOSEN):
        _check_icon(wanted["icon"])
    swap = None
    if "exefs" in wanted and pm.versions(place):
        swap = _swap_packs(pm, folder, place, wanted)
    # The dump before this one, whose modules may come along.
    exefs = wanted.get("exefs")
    was = profiles.game_info(folder)["local"].get("exefs") if exefs else ""
    _rewrite_local(pm, os.path.join(place, pm.LOCAL_NAME), wanted)
    if swap:
        before, leaving, after = swap
        work.write_kept(folder, before, leaving)
        work.write_kept(folder, after, {})
    if was and exefs:
        work.carry_modules(was, exefs)
    return {"local": profiles.game_info(folder)["local"]}


# --- the pack chosen at the end of a build ------------------------------------

def _other_version(place):
    """The version this process works for, when it is not the chosen one."""
    pm = core.profile_mod()
    version = pm.chosen_version(place)
    if version is not None and version != pm.local_version(place):
        return version
    return None


def version_local(folder):
    """{shader_pack, movie_pack} of the version this process works for."""
    place = profiles.profile_dir(folder)
    version = _other_version(place)
    if version is None:
        source = profiles.read_keys(place)[0]
    else:
        source = work.read_kept(folder, version)
    return {key: source.get(key, "") for key in work.PACK_KEYS}


def choose_pack(folder, key, value):
    """Chooses a built pack: in local.ini, or with its version when the
    choice has moved to another one since the build began."""
    version = _other_version(profiles.profile_dir(folder))
    if version is None:
        _set_local(folder, _requested(core.profile_mod(), ["%s=%s" % (key, value)]))
        return
    kept = work.read_kept(folder, version)
    kept[key] = core.full(value) if value else ""
    work.write_kept(folder, version, {name: path for name, path in kept.items() if path})


# --- adopt-local ------------------------------------------------------------------

def _copy_in(source, target):
    shutil.copyfile(source, target + ".tmp")
    os.replace(target + ".tmp", target)


def _adopt_settings(theirs_top, mine_top):
    """local.ini, and the record of what went to the card, for games that have
    none here."""
    for folder in sorted(os.listdir(mine_top)):
        mine = os.path.join(mine_top, folder)
        theirs = os.path.join(theirs_top, folder)
        local = os.path.join(theirs, "local.ini")
        if not os.path.isfile(os.path.join(mine, "profile.ini")) or \
                not os.path.isfile(local) or os.path.exists(os.path.join(mine, "local.ini")):
            continue
        _copy_in(local, os.path.join(mine, "local.ini"))
        record = os.path.join(theirs, copied_record.COPIED_NAME)
        kept = os.path.join(mine, copied_record.COPIED_NAME)
        if os.path.isfile(record) and not os.path.exists(kept):
            shutil.copyfile(record, kept)
        yield folder


def _adopt_profiles(theirs_top, mine_top):
    """Profiles only the other checkout has and that were used there."""
    for folder in sorted(os.listdir(theirs_top)):
        theirs, mine = os.path.join(theirs_top, folder), os.path.join(mine_top, folder)
        if folder.startswith(".") or not re.fullmatch(profiles.FOLDER_NAME, folder):
            continue
        if os.path.exists(mine) or not all(os.path.isfile(os.path.join(theirs, name))
                                           for name in ("profile.ini", "local.ini")):
            continue
        shutil.rmtree(mine + ".tmp", ignore_errors=True)
        shutil.copytree(theirs, mine + ".tmp")
        os.replace(mine + ".tmp", mine)
        yield folder


def cmd_adopt_local(args):
    core.usage(args, 1, "usage: adopt-local <other checkout>")
    other = core.full(args[0])
    if other == core.REPO:
        return {"copied": []}
    theirs = os.path.join(other, "games")
    if not os.path.isdir(theirs):
        raise core.Failure("bad_folder", "%s has no games folder." % other)
    mine = profiles.games_dir()
    settings = list(_adopt_settings(theirs, mine))
    return {"copied": settings, "profiles": list(_adopt_profiles(theirs, mine))}
