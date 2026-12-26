# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The games of a checkout and the dump chosen for each: what a profile says,
which dump folder an exefs belongs to, and whether that dump can be used."""
import os
import re

import engine_core as core

# local.ini's icon after "Remove the icon": none at all, not even the dump's.
NO_ICON_CHOSEN = "none"
NO_ICON = ("No icon chosen: the home screen shows a gray \"?\" for this title. Choose an icon "
           "before building it.")
# Pictures a dump folder may bring, and how a JPEG and a PNG begin.
DUMP_ICONS = ("icon.jpg", "icon.png")
_PICTURE_STARTS = (b"\xff\xd8", b"\x89PNG\r\n\x1a\n")
FOLDER_NAME = r"[A-Za-z0-9._\-]+"
_MODULE_PATCH = re.compile(r"\bnro\d+\+")
# The profile lines that patch the game.
_PATCH_KEYS = ("patch", "code", "present_gate", "frame_steps")


# --- where things are ---------------------------------------------------------

def games_dir():
    return core.repo_path("games")


def profile_dir(folder):
    """games/<folder>, once it is sure to be a game with a profile."""
    name = folder or ""
    if name.startswith(".") or not re.fullmatch(FOLDER_NAME, name):
        raise core.Failure("bad_folder", "%r is not a game folder name" % folder)
    place = os.path.join(games_dir(), folder)
    if os.path.isfile(os.path.join(place, "profile.ini")):
        return place
    raise core.Failure("no_profile", "games/%s has no profile.ini" % folder,
                       "Choose one of the games in the list.")


def read_keys(d):
    """({key: value}, patch values) of a profile; a key given twice has its
    last value."""
    pm = core.profile_mod()
    values, patches = {}, []
    try:
        for _place, text in pm.lines(d):
            key, value = (part.strip() for part in text.split("=", 1))
            values[key] = value
            if key in _PATCH_KEYS:
                patches.append(value)
    except pm.ProfileError as e:
        raise core.Failure("bad_profile", core.redact(str(e)))
    return values, patches


def nsp_path(info):
    return core.profile_mod().nsp_path(core.REPO, info["name"], info["folder"])


def local_path(info, key):
    """A path of the game's local.ini, with ~ read; "" when none is chosen."""
    return os.path.expanduser((info.get("local") or {}).get(key) or "")


def movie_pack_made(pack):
    """{size, fps} the app wrote beside a movie pack it made, or None."""
    record = core.read_json(pack + ".json")
    try:
        return {key: str(record[key]) for key in ("size", "fps")}
    except (KeyError, TypeError):
        return None


# --- the dump's folder ----------------------------------------------------------
# It holds base/ (the game as sold) and updates/<version>/, each with an exefs
# and its romfs side by side.

def _bare(path):
    return os.path.abspath(os.path.expanduser(path)).rstrip("/\\")


def dump_root(exefs):
    """The dump folder around <root>/base/exefs or <root>/updates/<n>/exefs;
    "" for an exefs anywhere else."""
    if not exefs:
        return ""
    holder, leaf = os.path.split(_bare(exefs))
    if leaf != "exefs":
        return ""
    above, part = os.path.split(holder)
    if part == "base":
        return above
    top, group = os.path.split(above)
    return top if part.isdigit() and group == "updates" else ""


def _picture(path):
    try:
        with open(path, "rb") as f:
            start = f.read(8)
    except OSError:
        return False
    return start.startswith(_PICTURE_STARTS)


def dump_icon(exefs):
    """The game's own icon, or "". It is looked for in the dump folder, where
    unpacking a NUP puts it, then beside exefs/ when romfs/ is there too: a
    plain dump, never just any folder such as Downloads."""
    if not exefs:
        return ""
    beside = os.path.dirname(_bare(exefs))
    if not os.path.isdir(os.path.join(beside, "romfs")):
        beside = ""
    for place in (dump_root(exefs), beside):
        if not place:
            continue
        for name in DUMP_ICONS:
            path = os.path.join(place, name)
            if _picture(path):
                return path
    return ""


def icon_line(icon, dump=""):
    """What the title step says about the icon (PKP2NX brings no cover art)."""
    if icon == NO_ICON_CHOSEN or not (icon or dump):
        return "\n" + NO_ICON
    if icon:
        return "\nIcon: %s" % icon
    return "\nIcon: your dump's own, taken when you build (%s)" % dump


# --- one game -------------------------------------------------------------------

def _word(keys, name):
    """A profile value without the comment after it."""
    return keys.get(name, "").split(" #", 1)[0].strip()


def _names_of_versions(pm, place):
    try:
        return pm.game_versions(place)
    except pm.ProfileError:
        return {}


def game_info(folder):
    """What a front end is told about a game."""
    place = profile_dir(folder)
    keys, patches = read_keys(place)
    pm = core.profile_mod()
    local = {key: keys.get(key, "") for key in pm.LOCAL_KEYS}
    try:
        version = int(keys.get("version", "0"), 0)
    except ValueError:
        version = None
    several = pm.versions(place)
    version_dir = pm.version_dir(place) if several else None
    names = _names_of_versions(pm, place)
    shader_dirs = [d for d in (place, version_dir) if d]
    pack = local["movie_pack"]
    return {
        "folder": folder,
        "name": keys.get("name", folder),
        "version": version,
        # The game's own name (game_version) by version number; a version
        # without one is shown by its number.
        "version_names": {str(number): name for number, name in names.items()},
        # Still being made: listed only when asked for.
        "experimental": _word(keys, "experimental").lower() in ("1", "yes", "true", "on"),
        # "overclocking = required": front ends list such a game apart.
        "overclocking": _word(keys, "overclocking") == "required",
        "local": local,
        "has_local": os.path.isfile(os.path.join(place, pm.LOCAL_NAME)),
        "movie_pack_made": movie_pack_made(os.path.expanduser(pack)) if pack else None,
        # A patch names nro<n>+...: the game loads modules, which must be
        # beside the dump before its shaders can be read.
        "loads_modules": any(map(_MODULE_PATCH.search, patches)),
        "custom_shaders": any(os.path.isdir(os.path.join(d, "custom_shaders"))
                              for d in shader_dirs),
        # versions/<n>/ of a profile of several, else its one version.
        "versions": several or ([] if version is None else [version]),
        "several_versions": bool(several),
        "dump_root": dump_root(local["exefs"]),
        "dump_icon": dump_icon(local["exefs"]),
    }


def cmd_games(_args):
    top = games_dir()
    found = []
    for name in sorted(os.listdir(top)) if os.path.isdir(top) else []:
        if not os.path.isfile(os.path.join(top, name, "profile.ini")):
            continue
        try:
            found.append(game_info(name))
        except core.Failure as e:
            found.append({"folder": name, "error": e.text})
    return {"games": found}


# --- whether the dump will do -----------------------------------------------------

def version_name(v, info=None):
    """A version in a message: the game's own name for it when the profile
    has one."""
    number = "update %d" % v if v != 0 else "the base game"
    own = (info or {}).get("version_names", {}).get(str(v))
    return "version %s (%s)" % (own, number) if own else number


def made_for(info):
    """The versions the profile is made for, in a message."""
    names = [version_name(v, info) for v in info["versions"]]
    return core.listing(names, "or") or "another version"


def too_new(info, *numbers):
    """What to do about updates later than every version of the profile, as the
    end of a message; empty when none is."""
    newest = max(info["versions"], default=None)
    if newest is None or not any(n is not None and n > newest for n in numbers):
        return ""
    return " This newer update of the game is not supported yet. Stay on %s for now." % (
        version_name(newest, info))


def dump_paths(info):
    """(exefs, romfs, modules) of the chosen dump, as absolute paths. With none
    chosen they are in the current folder: ask for local.ini's exefs first."""
    exefs = os.path.abspath(local_path(info, "exefs"))
    beside = os.path.dirname(exefs)
    return (exefs, *(os.path.join(beside, name) for name in ("romfs", "modules")))


def dump_check(info):
    """(good, what to show) for the game's chosen dump."""
    exefs = local_path(info, "exefs")
    if exefs:
        return exefs_check(info, exefs)
    return False, ("No dump chosen yet. Choose its folder, the one with the base game and the "
                   "updates in it.")


def _is_a_file(path):
    try:
        with open(path, "rb") as f:
            is_nup = f.read(3) == b"NUP"
    except OSError:
        is_nup = False
    if is_nup:
        return "%s is a NUP file: extract it first." % path
    return "%s is a file: choose your dump's folder." % path


def _incomplete(exefs):
    """What keeps a folder from being a whole exefs with its romfs, or None."""
    if os.path.isfile(exefs):
        return _is_a_file(exefs)
    if not os.path.isdir(exefs):
        return core.not_there(exefs)
    if not os.path.isfile(os.path.join(exefs, "main.npdm")):
        return "%s has no main.npdm." % exefs
    if not os.path.isdir(os.path.join(os.path.dirname(exefs.rstrip("/\\")), "romfs")):
        return "No romfs folder next to %s." % exefs
    # A module of a copy that stopped half way still has its ID in the header,
    # and would only fail much later, at the shaders.
    try:
        names = os.listdir(exefs)
    except OSError:
        return None
    cut_short = core.profile_mod().nso_cut_short
    for name in sorted(names):
        short = cut_short(os.path.join(exefs, name))
        if short:
            return "%s in %s is cut short: %d of %d bytes. Copy the dump again." % (
                name, exefs, short[0], short[1])
    return None


def exefs_check(info, exefs, version=None):
    """(good, what to show) for `exefs` as the game's dump; for a profile of
    several versions, as `version`. Without info only the files are checked."""
    problem = _incomplete(exefs)
    if problem:
        return False, problem
    if info is None:
        return True, exefs
    update = re.search(r"[/\\]updates[/\\](\d+)[/\\]exefs[/\\]?$", exefs)
    number = int(update.group(1)) if update else None
    several = info["several_versions"]
    if update and info["versions"] and not several and number not in info["versions"]:
        return False, "This dump is update %s; the profile is made for %s.%s" % (
            update.group(1), made_for(info), too_new(info, number))
    if version is None and several:
        # The code says which version it is, not the folder: a later update
        # merged into its base game sits in base/.
        pm = core.profile_mod()
        place = profile_dir(info["folder"])
        version = pm.matching_version(place, exefs)
        if version is None:
            # Another build than every one of them; code that cannot be read
            # passes, as for a profile of one version.
            try:
                other = all(pm.dump_mismatch(place, exefs, v) for v in info["versions"])
            except pm.ProfileError as e:
                return False, str(e)
            if not other:
                return True, exefs
            where = " (update %s)" % update.group(1) if update else ""
            return False, "This dump%s is not %s, the ones the profile is made for.%s" % (
                where, made_for(info), too_new(info, number))
    wrong = dump_wrong(info, exefs, version)
    return (False, wrong) if wrong else (True, exefs)


def dump_wrong(info, exefs=None, version=None):
    """The message for a dump of another update than the profile's module_id
    lines name, else None."""
    if exefs is None:
        exefs = local_path(info, "exefs")
    if not (exefs and os.path.isdir(exefs)):
        return None
    pm = core.profile_mod()
    try:
        differs = pm.dump_mismatch(profile_dir(info["folder"]), exefs, version)
    except pm.ProfileError as e:
        return str(e)
    if not differs:
        return None
    wanted = info["version"] if version is None else version
    return pm.wrong_update(wanted, info["version_names"].get(str(wanted)))


def refuse_wrong_dump(info):
    """Stops a command that would build or copy from a dump of another update."""
    wrong = dump_wrong(info)
    if wrong:
        raise core.Failure("wrong_update", wrong, "Choose a dump of that update.")
