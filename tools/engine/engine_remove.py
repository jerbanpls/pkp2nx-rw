# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Removing a game's parts: from the card (remove), and what the app made on
this computer (remove-local). The front end's dialog is the question asked."""
import os
import shutil

import engine_card as cards
import engine_copied as record
import engine_core as core
import engine_dumps as dumps
import engine_packs as packs
import engine_profiles as profiles
import engine_work as work

# Parts on the card (sdftp.py rm-game, as the settings app's Remove) and their
# names for the player.
REMOVE_TITLES = (("title", "Title (NSP)"), ("code", "Game Code"), ("romfs", "Game Data"),
                 ("pack", "Shader Pack"), ("fix", "Shader Fix Pack"), ("movies", "Movie Pack"),
                 ("settings", "Settings"), ("logs", "Logs"))
# What each takes off the copy record. The pack's record holds its fix pack.
REMOVE_RECORDS = {"title": ("title",), "code": ("code",), "romfs": ("romfs",),
                  "pack": ("pack",), "fix": ("pack",), "movies": ("movies",),
                  "settings": (), "logs": (),
                  "all": record.COPY_PARTS}
LOCAL_TITLES = {"nsp": "Title (NSP)", "pack": "Shader Pack", "work": "Shader Build Files",
                "movies": "Movie Pack"}
LOCAL_PARTS = tuple(LOCAL_TITLES)  # never the dump, its modules or the profile
PACK_FILES = ["shaders.pack", *("shaders.%d.pack" % k for k in range(1, 8)),
              "shaders.fix.pack", "shaders.sbuf", "shaders.gsfold", "shaders.uam.json"]
PACK_FILES += [name + ".tmp" for name in PACK_FILES]  # what a stopped build left
_PACK_PARTS = (("shader_pack", "pack"), ("movie_pack", "movies"))  # local.ini's key, the part
_KEPT_EXTRACT = "shader-images.txt"  # image formats learned from console runs


def _split_dry(args):
    return "--dry-run" in args, [a for a in args if a != "--dry-run"]


def _would(targets):
    return [{"part": part, "path": path} for part, path in targets]


# --- on the card -----------------------------------------------------------------------

def remove_parts(args):
    single = [p for p in REMOVE_RECORDS if p != "all"]
    if len(args) != 2:
        raise core.Failure("usage", "usage: remove <folder> <part>[,<part>...] [--dry-run]; "
                           "parts: %s, or all" % " ".join(single))
    parts = list(filter(None, args[1].split(",")))
    known = bool(parts) and set(parts) <= set(REMOVE_RECORDS)
    if not known or ("all" in parts and len(parts) > 1):
        raise core.Failure("usage", "Parts: %s, or all alone." % ", ".join(single))
    return parts


def cmd_remove(args, via):
    dry, args = _split_dry(args)
    parts = remove_parts(args)
    folder = args[0]
    place = profiles.profile_dir(folder)

    def remove(sd, card):
        profile = sd.read_profile(place)
        name = profile["folder"]
        title = sd.o2n_profile.title_name(profile["name"], name)
        if dry:
            return {"would": _would(sd.remove_game(card, name, title, parts, dry=True))}
        ours = record.record_is_cards(folder, record.read_card_id(sd, card))
        if ours:
            # Off the record first: a removal that stops half way shows them
            # as not copied, and the next copy sends them again.
            record.drop_copied(folder, [r for p in parts for r in REMOVE_RECORDS[p]],
                               keep_title="all" not in parts)
        files = 0

        def done(_path):
            nonlocal files
            files += 1
            if files % 25 == 1:
                core.progress("remove", files, 0, "files", "Removing")

        removed = _would(sd.remove_game(card, name, title, parts, done=done))
        return {"removed": removed, "files": files, "record": ours,
                "title_note": "all" in parts}

    answer = cards.with_card(via, remove)
    answer["game"] = folder
    return answer


# --- on this computer ----------------------------------------------------------------------

def app_folders(folder):
    """Where the app writes for a game: its work folder and, in the output
    folder, its packs."""
    places = [os.path.join(work.work_root(), folder)]
    output = core.profile_mod().output_root()
    if output:
        places.append(os.path.join(output, "packs", folder))
    return [os.path.realpath(place) for place in places]


def _names(folder):
    return sorted(os.listdir(folder)) if os.path.isdir(folder) else []


def _nsp_files(folder, info, versions):
    nsp = profiles.nsp_path(info)
    yield nsp
    yield nsp + ".json"


def _own_packs(folder, info, versions):
    for version in versions:
        built = work.read_built(folder, version).get("pack")
        homes = {work.job_dir(folder, version)}
        if built:
            homes.add(os.path.dirname(os.path.abspath(built)))
        target = work.pack_target(folder, version)
        if target:
            homes.add(os.path.dirname(target))
        for home in sorted(homes):
            # A pack in what is not the app's folder now (the output folder
            # has changed since) is left alone.
            real = os.path.realpath(home)
            if any(core.under(real, own) for own in app_folders(folder)):
                for name in PACK_FILES:
                    yield os.path.join(home, name)


def _work_files(folder, info, versions):
    for version in versions:
        home = work.job_dir(folder, version)
        yield os.path.join(home, "build")
        extract = os.path.join(home, "extract")
        for name in _names(extract):
            if name != _KEPT_EXTRACT:
                yield os.path.join(extract, name)
        for name in _names(home):
            if name.startswith(work.JOB_LOG):
                yield os.path.join(home, name)
        yield os.path.join(home, packs.PACK_CHECK_NAME)  # made again when needed


def _movie_files(folder, info, versions):
    for version in versions:
        yield os.path.join(work.job_dir(folder, version), "movies")
        target = work.pack_target(folder, version)
        if target:
            movies = os.path.join(os.path.dirname(target), "movies.pack")
            yield movies
            yield movies + ".json"


_FINDERS = (("nsp", _nsp_files), ("pack", _own_packs), ("work", _work_files),
            ("movies", _movie_files))


def _guard(folder, info, targets):
    """Each target must be in the app's folders for the game (the title: its
    two files) and away from the dump."""
    allowed = app_folders(folder)
    nsp = os.path.realpath(profiles.nsp_path(info))
    # Without a chosen dump dump_paths would name the current folder.
    dump = [os.path.realpath(p) for p in profiles.dump_paths(info)] \
        if info["local"].get("exefs") else []
    for part, path in targets:
        # The folder resolved, the entry itself not: a link is removed, not
        # followed.
        real = os.path.join(os.path.realpath(os.path.dirname(path)), os.path.basename(path))
        inside = any(real.startswith(own + os.sep) for own in allowed) or \
            (part == "nsp" and real in (nsp, nsp + ".json"))
        touches = any(core.under(real, x) or x.startswith(real + os.sep) for x in dump)
        if touches or not inside:
            raise core.Failure("not_ours",
                               "%s is not a file the app made for this game." % path)


def local_targets(folder, info, parts):
    """[(part, path)] of the app's files that exist for these parts."""
    versions = work.game_versions(folder)
    targets, seen = [], set()
    for part, find in _FINDERS:
        if part not in parts:
            continue
        for path in find(folder, info, versions):
            if path not in seen and os.path.lexists(path):
                seen.add(path)
                targets.append((part, path))
    _guard(folder, info, targets)
    return targets


def local_remove_state(folder, info):
    """state's list: each part that has files here."""
    try:
        targets = local_targets(folder, info, LOCAL_PARTS)
    except core.Failure:
        return []
    listed = []
    for part in LOCAL_PARTS:
        paths = [path for owner, path in targets if owner == part]
        if paths:
            listed.append({"id": part, "title": LOCAL_TITLES[part], "paths": paths})
    return listed


def remove_local_path(path):
    """A file, a link (not followed) or a folder."""
    if os.path.islink(path) or not os.path.isdir(path):
        os.remove(path)
    else:
        shutil.rmtree(path)


def _forget_job(folder):
    """Nothing is left to go on from: job.json keeps only what was built."""
    for version in work.game_versions(folder):
        job = work.read_job_file(folder, version)
        if job is None:
            continue
        path = os.path.join(work.job_dir(folder, version), work.JOB_FILE)
        if job.get("built"):
            core.write_json(path, {"built": job["built"]}, indent=1)
        else:
            os.remove(path)


def _unchoose(folder, targets):
    """A pack or movie pack chosen among what went is chosen no more, for no
    version of the game. The console's copy stays: off the record, or the next
    copy would take the movie pack off the card."""
    def went(path):
        path = core.full(path) if path else ""
        return bool(path) and not os.path.lexists(path) and \
            any(core.under(path, target) for target in targets)

    for key, part in _PACK_PARTS:
        if went(dumps.version_local(folder).get(key)):
            dumps.choose_pack(folder, key, "")
            record.drop_copied(folder, [part])
    for version in work.game_versions(folder):
        kept = work.read_kept(folder, version)
        left = {key: path for key, path in kept.items() if path and not went(path)}
        for key, part in _PACK_PARTS:
            stamp = (record.read_copied(folder).get(part) or {}).get("stamp")
            if went(kept.get(key)) and stamp and stamp[0] == core.full(kept[key]):
                record.drop_copied(folder, [part])
        if any(went(path) for path in kept.values()):
            work.write_kept(folder, version, left)


def _remove_all(targets):
    for _part, path in targets:
        try:
            remove_local_path(path)
        except OSError as e:
            raise core.Failure("not_deleted", "%s could not be deleted (%s)." %
                               (e.filename or path, e.strerror or e),
                               "Close other programs that use the file, then try again.")


def cmd_remove_local(args):
    """Only what the app made: never a pack chosen by hand elsewhere."""
    dry, args = _split_dry(args)
    if len(args) != 2:
        raise core.Failure("usage", "usage: remove-local <folder> <part>[,<part>...] "
                           "[--dry-run]; parts: %s" % " ".join(LOCAL_PARTS))
    folder = args[0]
    parts = list(filter(None, args[1].split(",")))
    if not parts or not set(parts) <= set(LOCAL_PARTS):
        raise core.Failure("usage", "Parts: %s." % ", ".join(LOCAL_PARTS))
    profiles.profile_dir(folder)
    info = profiles.game_info(folder)
    if set(parts) & {"pack", "work", "movies"} and \
            any(work.job_running(folder, v) for v in work.game_versions(folder)):
        raise core.Failure("job_running", "A build of this game is running.", "Stop it first.")
    targets = local_targets(folder, info, parts)
    if dry:
        return {"would": _would(targets), "game": folder}
    try:
        _remove_all(targets)
    finally:  # what went before a file in use stopped it is gone
        files = [path for part, path in targets if part == "work"]
        if "work" in parts and not (files and all(map(os.path.lexists, files))):
            _forget_job(folder)
        _unchoose(folder, [os.path.abspath(path) for _part, path in targets])
    return {"removed": _would(targets), "game": folder}
