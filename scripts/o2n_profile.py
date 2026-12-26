# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Game profiles: finding, reading and checking them (format: docs/profile.md).

pack-game.py, sdftp.py, the shader builder and the desktop app all go through
this module, so they agree on what a profile says. It covers four things:

  reading     which files make up a profile, and their `key = value` lines
  versions    which update of the game a profile is read for
  outputs     where titles and shader packs of a game are written
  dumps       whether a dump is the update a profile was made for

A profile is normally a folder of games/. profile.ini describes the title;
patches/ adds keys file by file, in name order; local.ini (never in git) has
this computer's paths. If the game has several updates, versions/<number>/
holds version.ini, patches/, asm/ and custom_shaders/ of each one, and a patch
file there wins over the shared one of the same name. A lone .ini file with
everything in it also works.
"""
import os
import re
import struct

PROFILE_NAME, LOCAL_NAME, VERSION_NAME = "profile.ini", "local.ini", "version.ini"
PATCH_DIR, VERSIONS_DIR = "patches", "versions"
_REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# The commented local.ini a new profile starts from.
TEMPLATE = os.path.join(_REPO, "games", "local.ini.template")

# --- which key belongs in which file ---

# Keys that differ from one update to the next: a version's version.ini.
VERSION_TITLE_KEYS = ("module_id", "game_version", "earlier_version", "romfs_files", "romfs_bytes")
# Keys for building the title, never sent to the console: profile.ini.
TITLE_KEYS = (
    "name", "author", "folder", "title_id", "local_comm_id",
    "version", "display_version", "experimental", "overclocking",
    "save_size", "save_size_max", "save_journal_size", "save_journal_size_max",
) + VERSION_TITLE_KEYS
# Keys about this computer or this console: local.ini, and what each one is.
_PATH, _CHOICE = "a path on this machine", "a choice for this console"
_LOCAL = {
    "exefs": _PATH, "icon": _PATH, "shader_pack": _PATH, "movie_pack": _PATH,
    "handheld_clocks": _CHOICE,
    # Written by older desktop apps. Accepted so their files still load; the app
    # itself always re-encodes with MOVIE_DEFAULTS.
    "movie_size": _CHOICE, "movie_fps": _CHOICE,
}
LOCAL_KEYS = tuple(_LOCAL)

CLOCKS = ("retail", "memory_1600", "system")  # handheld_clocks; [0] unless said otherwise
OVERCLOCKING = ("not_required", "required")   # "required": listed apart in the desktop app
MOVIE_DEFAULTS = dict(movie_size="1280x720", movie_fps="30")
MOVIE_MAX = (1280, 720)

# Keys that no longer exist, each with the reason shown to whoever still has
# one. src/common/config.c (k_gone) does the same for game.ini.
GONE_KEYS = {
    "reclaim_own": "what the game maps for itself is always given back",
    "gpu_compute_order": "compute work is ordered as the game asks for it, nothing is added",
    "movie_max_rate": "the size and frame rate of a movie decide its bitrate",
}


class ProfileError(Exception):
    """A profile that cannot be used; the text is for the person who wrote it."""


def value_of(key, text):
    """The value in `text`, what a line has behind `key =`: without a note
    (` # ...`) at its end. A path is taken whole, as a folder can have such a
    name; the desktop app reads and writes it so, too."""
    return (text if _LOCAL.get(key) == _PATH else text.split(" #", 1)[0]).strip()


def _split(line):
    """`key = value  # note` as (key, value)."""
    key, _, rest = line.partition("=")
    key = key.strip()
    return key, value_of(key, rest)


def movie_problem(key, value):
    """What is wrong with the value of movie_size or movie_fps; None if nothing."""
    if key == "movie_fps" and value != "original":
        if not value.isdigit() or not 0 < int(value) <= 240:
            return "movie_fps is a whole number from 1 to 240, or original"
    if key == "movie_size":
        sides = value.split("x")
        whole = len(sides) == 2 and all(side.isdecimal() for side in sides)
        if not whole or any(not 16 <= int(side) <= most for side, most in zip(sides, MOVIE_MAX)):
            return ("movie_size is a width and a height like 960x540, from 16x16 to %dx%d"
                    % MOVIE_MAX)
    return None


def _bad_value(key, value):
    """The complaint about a value from a fixed set, or None."""
    if key == "experimental":
        switch = ("0", "1", "yes", "no", "true", "false", "on", "off")
        return None if value.lower() in switch else "experimental must be 1 or 0"
    for name, allowed in (("overclocking", OVERCLOCKING), ("handheld_clocks", CLOCKS)):
        if key == name and value not in allowed:
            return "%s must be %s or %s" % (name, ", ".join(allowed[:-1]), allowed[-1])
    return movie_problem(key, value)


def _misplaced(key, kind, several):
    """The complaint about a key that stands in the wrong kind of file, or None."""
    if kind == "title" and several and (key == "version" or key in VERSION_TITLE_KEYS):
        return ("%s goes in %s/<version>/%s of a profile with %s/ (the version is the folder's name)"
                % (key, VERSIONS_DIR, VERSION_NAME, VERSIONS_DIR))
    if key in TITLE_KEYS:
        if kind == "patches":
            return "%s goes in %s" % (key, PROFILE_NAME)
        if kind == "version" and key not in VERSION_TITLE_KEYS:
            return "%s goes in %s (shared by the versions)" % (key, PROFILE_NAME)
    return None


def _complaint(key, value, kind, several):
    """Why this line may not stand in a file of this kind, or None."""
    if key in GONE_KEYS:
        return "%s is gone: %s. Delete the line (docs/profile.md)" % (key, GONE_KEYS[key])
    is_local = key in LOCAL_KEYS
    if kind == "local" and not is_local:
        return ("%s does not go in %s, which holds only this machine's paths and choices (%s)"
                % (key, LOCAL_NAME, ", ".join(LOCAL_KEYS)))
    if is_local and kind in ("title", "patches"):
        return "%s is %s: put it in %s next to %s (git-ignored)" % (
            key, _LOCAL[key], LOCAL_NAME, PROFILE_NAME)
    return _bad_value(key, value) or _misplaced(key, kind, several)


# --- reading ---

def _text_of(path, encoding=None):
    """What a text file holds; "" if it cannot be read."""
    try:
        with open(path, encoding=encoding) as f:
            return f.read()
    except OSError:
        return ""


def _start_of(path, most):
    """(the first `most` bytes of a file, its length); (b"", 0) if it cannot be read."""
    try:
        with open(path, "rb") as f:
            return f.read(most), os.fstat(f.fileno()).st_size
    except OSError:
        return b"", 0


def _inside(folder):
    """(names of folders, names of files) in a folder; none if it cannot be read."""
    return next(os.walk(folder), (folder, [], []))[1:]


def profile_folder(path):
    """The folder of a profile given by its folder or its profile.ini; None
    for a profile that is a single file."""
    folder, name = (path, PROFILE_NAME) if os.path.isdir(path) else os.path.split(path)
    return folder if name == PROFILE_NAME else None


def _patch_files(folders):
    """{name: path} of the .ini files in these folders, later folders winning."""
    found = {}
    for folder in filter(os.path.isdir, folders):
        for name in os.listdir(folder):
            if name.endswith(".ini") and name[0] != ".":
                found[name] = os.path.join(folder, name)
    return found


def files(path, version=None):
    """[(file, kind)] of a profile in the order they are read. kind is
    "title", "version", "patches", "local", or "single" for a lone file.
    `version` picks the update; left out, it is chosen_version(path)."""
    folder = profile_folder(path)
    if folder is None:
        return [(path, "single")]
    title = os.path.join(path, PROFILE_NAME) if folder == path else path
    order = [(title, "title")]
    patch_dirs = [os.path.join(folder, PATCH_DIR)]
    if versions(path):
        own = version_dir(path, version)
        order.append((os.path.join(own, VERSION_NAME), "version"))
        patch_dirs.append(os.path.join(own, PATCH_DIR))
    # By name: the settings app shows its rows in the order of these files.
    order.extend((file, "patches") for _name, file in sorted(_patch_files(patch_dirs).items()))
    local = _local_file(path)
    return order + ([(local, "local")] if os.path.exists(local) else [])


def _key_lines(file):
    """(line number, text) of the lines of a file that set a key."""
    try:
        with open(file) as f:
            content = f.read()
    except OSError as e:
        raise ProfileError("cannot read profile %s (%s)" % (file, e))
    for number, raw in enumerate(content.splitlines(), 1):
        text = raw.strip()
        if "=" in text and text[0] not in "#;":
            yield number, text


def lines(path, version=None):
    """[(where, "key = value")] of the whole profile, where being
    "<file> line <n>". Raises ProfileError for a file that cannot be read, a
    key that stands in the wrong file or is gone, and a value that is none of
    the allowed ones. A version's folder counts as a line `version = <its name>`."""
    several = bool(versions(path))
    found = []
    for file, kind in files(path, version):
        if kind == "version":
            folder = os.path.dirname(file)
            found.append((folder + " (the folder's name)", "version = " + os.path.basename(folder)))
            if not os.path.exists(file):  # nothing to say beyond its number
                continue
        for number, text in _key_lines(file):
            where = "%s line %d" % (file, number)
            why = _complaint(*_split(text), kind, several)
            if why:
                raise ProfileError("%s: %s" % (where, why))
            found.append((where, text))
    return found


def local_from_template(exefs):
    """The text of a new local.ini for the dump at `exefs`."""
    with open(TEMPLATE) as f:
        text = f.read()
    filled, hits = re.subn(r"(?m)^# exefs = .*$", lambda _m: "exefs = " + exefs, text)
    if hits != 1:
        raise ProfileError("%s should have one line '# exefs = ...', but has %d" % (TEMPLATE, hits))
    return filled


def _local_file(path):
    """The local.ini of a profile, there or not; None for a single file."""
    folder = profile_folder(path)
    return None if folder is None else os.path.join(folder, LOCAL_NAME)


def where_local(path):
    """The file a message should name for this machine's paths."""
    return _local_file(path) or path


# --- versions ---

# "<folder>:<version>": reads that profile for that version whatever local.ini
# says. The desktop app sets it, so that a build under way does not change
# course when another dump is chosen.
PIN_ENV = "O2N_PROFILE_PIN"


def _versions_place(path):
    """Where a profile has its versions, if it has any; None for a single file."""
    folder = profile_folder(path)
    return os.path.join(folder, VERSIONS_DIR) if folder else None


def versions(path):
    """The numbers of the updates a profile covers, lowest first; [] if it
    has no versions/ folder."""
    place = _versions_place(path)
    names = _inside(place)[0] if place else []
    return sorted(int(name) for name in names if name.isdigit())


def version_dir(path, version=None):
    """The folder of one version (left out: the chosen one), or None for a
    profile without versions."""
    place = _versions_place(path)
    number = chosen_version(path) if version is None else version
    return os.path.join(place, str(number)) if place and number is not None else None


def shader_source(path, key):
    """The file our shader `key` is made from: custom_shaders/<key>.glsl, or
    .edit for an edit of the game's own shader, the version's before the
    game's. If there is none, where the game's .glsl would be."""
    folders = [f for f in (version_dir(path), profile_folder(path) or os.path.dirname(path)) if f]
    places = [os.path.join(f, "custom_shaders", key + end)
              for f in folders for end in (".glsl", ".edit")]
    return next((p for p in places if os.path.isfile(p)), places[-2])


def version_keys(path, version):
    """{key: value} of one version's version.ini ({} without the file)."""
    folder = version_dir(path, version)
    if folder is None:
        return {}
    text = _text_of(os.path.join(folder, VERSION_NAME), encoding="utf-8")
    pairs = [line.split("#", 1)[0].split("=", 1) for line in text.splitlines()]
    return {p[0].strip(): p[1].strip() for p in pairs if len(p) == 2}


def _whole(text):
    """The whole number a value is, also with 0x in front; None if it is none."""
    try:
        return int(text, 0)
    except ValueError:
        return None


def game_versions(path):
    """{version: the name players know it by, such as 1.1.1}, for the
    versions that give one (game_version)."""
    names = {}
    for asked in versions(path) or [None]:
        keys = dict(_split(line) for _where, line in lines(path, asked))
        number, name = _whole(keys.get("version", "")), keys.get("game_version")
        if name and number is not None:
            names[number] = name
    return names


def earlier_version(path, version):
    """The number this version had in an older release (its earlier_version),
    or None. Folders made then carry it."""
    was = version_keys(path, version).get("earlier_version", "")
    return int(was) if was.isdigit() else None


def version_folder(parent, path, version):
    """The folder in `parent` for things of one version. An older release's
    folder is used on as long as no new one exists, so nothing is made twice."""
    folder = os.path.join(parent, str(version))
    if not os.path.isdir(folder):
        before = earlier_version(path, version)
        if before is not None and os.path.isdir(os.path.join(parent, str(before))):
            return os.path.join(parent, str(before))
    return folder


def dump_version(exefs):
    """The version a dump's path tells: base/exefs is 0, updates/<n>/exefs
    is n, anything else None."""
    path = os.path.abspath(os.path.expanduser(exefs)).rstrip("/\\")
    above, name = os.path.split(path)
    above, number = os.path.split(above)
    if name == "exefs":
        if number == "base":
            return 0
        if number.isdigit() and os.path.basename(above) == "updates":
            return int(number)
    return None


def known_version(path, number):
    """The profile's version that goes, or went, by this number; else None."""
    if number is not None:
        for v in versions(path):
            if number in (v, earlier_version(path, v)):
                return v
    return None


def _is_build(path, exefs, version):
    """Whether the dump's code is this version's, by a module ID that was read."""
    boot = [name for name, _id in module_ids(path, version) if not name.startswith("nro")]
    if not boot or dump_mismatch(path, exefs, version) is not None:
        return False
    return any(nso_module_id(os.path.join(exefs, name)) for name in boot)


def matching_version(path, exefs):
    """Which of the profile's versions a dump is. Its code decides; the number
    in its path counts only when no version's code fits. None if neither does."""
    for v in reversed(versions(path)):
        if _is_build(path, exefs, v):
            return v
    return known_version(path, dump_version(exefs))


def version_for(path, exefs):
    """matching_version for a dump, or the newest version if there is no dump
    or it fits none."""
    found = matching_version(path, os.path.expanduser(exefs)) if exefs else None
    return versions(path)[-1] if found is None else found


def local_version(path):
    """The version of the dump named in local.ini (None without versions/)."""
    if not versions(path):
        return None
    rows = map(_split, _text_of(_local_file(path)).splitlines())
    return version_for(path, next((value for key, value in rows if key == "exefs"), ""))


def chosen_version(path):
    """The version a profile is read for: PIN_ENV's when it names this profile,
    else local_version. None without versions/."""
    known = versions(path)
    if not known:
        return None
    pinned, _, number = os.environ.get(PIN_ENV, "").rpartition(":")
    this = os.path.basename(os.path.normpath(profile_folder(path)))
    if pinned and pinned == this and number.isdigit() and int(number) in known:
        return int(number)
    return local_version(path)


# --- outputs ---

# A folder for everything made per game. Without it titles are written to
# build/games in the repository and packs stay where they were built. The
# runtime and the settings app never go there: they are the same for each game.
OUTPUT_ENV = "O2N_OUTPUT"

_WIN_PATH = re.compile(r"([A-Za-z]):(?:[\\/](.*))?")
_WSL_PATH = re.compile(r"[\\/]{2}wsl(?:\$|\.localhost)[\\/][^\\/]+(?:[\\/](.*))?", re.I)


def in_wsl():
    """True on Linux inside Windows (WSL): it says so in the environment, or in
    the kernel's name for programs started without that."""
    if os.name == "nt":
        return False
    return (bool(os.environ.get("WSL_DISTRO_NAME"))
            or "microsoft" in _text_of("/proc/sys/kernel/osrelease").lower())


def _from_windows(path):
    """The Linux name, inside WSL, of a Windows path; None for other paths."""
    drive, share = _WIN_PATH.fullmatch(path), _WSL_PATH.fullmatch(path)
    if drive:
        root, inside = "/mnt/" + drive.group(1).lower(), drive.group(2)
    elif share:
        root, inside = "", share.group(1)
    else:
        return None
    inside = (inside or "").replace("\\", "/").strip("/")
    return root + "/" + inside if inside or not root else root


def user_path(text, wsl=None):
    """A path someone typed or pasted, ready to open: without the spaces and
    the one pair of quotes around it, with ~ filled in, and in WSL with
    D:\\Dumps as /mnt/d/Dumps and \\\\wsl$\\Name\\srv as /srv. Nothing typed gives
    "". `wsl` says whether this is WSL; None finds out."""
    path = (text or "").strip()
    if len(path) > 1 and path[0] in "'\"" and path[-1] == path[0]:
        path = path[1:-1].strip()
    if not path:
        return ""
    inside_windows = in_wsl() if wsl is None else wsl
    return inside_windows and _from_windows(path) or os.path.expanduser(path)


def output_root():
    """The folder OUTPUT_ENV names, or None."""
    chosen = user_path(os.environ.get(OUTPUT_ENV))
    return os.path.abspath(chosen) if chosen else None


def _in_output(*names):
    """A place below output_root, or None without one."""
    root = output_root()
    return os.path.join(root, *names) if root else None


def title_name(name, folder):
    """A title's name as a file name, without what file systems and the
    console's loaders dislike; `folder` if that leaves nothing."""
    return "".join(re.findall(r"[A-Za-z0-9 ._()\-]", name)).strip() or folder


def nsp_path(repo, name, folder):
    """The file a game's title is written to."""
    place = _in_output("titles") or os.path.join(repo, "build", "games")
    return os.path.join(place, title_name(name, folder) + ".nsp")


def pack_path(folder, version=None, profile=None):
    """The shader pack's place in the output folder, or None without one:
    each game has its own folder there, and in it each version of `profile`,
    because files that belong to a pack lie beside it under fixed names."""
    place = _in_output("packs", folder)
    if place and version is not None:
        place = version_folder(place, profile, version)
    return place and os.path.join(place, "shaders.pack")


# --- dumps ---
#
# Patches fit one build of the game only. module_id lines name the builds: a
# module loaded at boot by the build ID in its NSO header, one loaded later
# (nro<n>) by its SHA-256, which the game's registration files (NRR) list.
# Tools compare before they copy or build anything, because the console would
# refuse at start. A file that is missing or unreadable is no evidence.

_MODULE_ID = re.compile(r"(rtld|main|sdk|subsdk[0-9]|nro[0-9]{1,2})\s+([0-9a-fA-F]+)")
_NRR_LIMIT = 16 * 1024 * 1024
_NSO_ID = slice(0x40, 0x60)


def module_ids(path, version=None):
    """[(module, lower-case hex)] of the profile's module_id lines."""
    ids = {}
    for where, line in lines(path, version):
        key, value = _split(line)
        if key != "module_id":
            continue
        match = _MODULE_ID.fullmatch(value)
        if not match:
            raise ProfileError("%s: module_id must be <module> <hex>: a boot module (main, sdk, ...) "
                               "and its build ID, or nro<n> and its SHA-256" % where)
        module, digits = match.groups()
        if module.startswith("nro"):
            fits, needs = len(digits) == 64, "a SHA-256 (64 hex digits)"
        else:
            fits = 16 <= len(digits) <= 64 and len(digits) % 2 == 0
            needs = "a build ID of 8 to 32 bytes in hex"
        if not fits:
            raise ProfileError("%s: module_id %s needs %s" % (where, module, needs))
        if module in ids:
            raise ProfileError("%s: a second module_id for %s" % (where, module))
        ids[module] = digits.lower()
    return list(ids.items())


def _nso_head(path, size):
    """(the first `size` bytes, the file's length) of an NSO, else None."""
    head, length = _start_of(path, size)
    return (head, length) if len(head) == size and head.startswith(b"NSO0") else None


def nso_module_id(path):
    """The 32 bytes of the module ID in an NSO's header; None for other files."""
    nso = _nso_head(path, _NSO_ID.stop)
    return nso and nso[0][_NSO_ID]


def nso_cut_short(path):
    """(length, length it should have) of an NSO that ends before its three
    segments do, as after a copy that broke off; None for a whole one and for
    other files. Only the header is read."""
    nso = _nso_head(path, 0x70)
    if nso is None:
        return None
    head, length = nso
    starts = struct.unpack_from("<I12xI12xI", head, 0x10)
    stored = struct.unpack_from("<3I", head, 0x60)
    end = max(map(sum, zip(starts, stored)))
    return (length, end) if length < end else None


def _nrr_table(data):
    """The SHA-256s one NRR lists, as hex; None if it is not a whole NRR."""
    if len(data) < 0x4c8 or not data.startswith(b"NRR0"):
        return None
    # Where offset and count stand depends on the console: byte 5 is 1 for Switch 2.
    start, count = struct.unpack_from("<2I", data, 0x4c0 if data[5] == 1 else 0x340)
    end = start + count * 32
    if end > len(data):
        return None
    return {data[at:at + 32].hex() for at in range(start, end, 32)}


def nrr_hashes(romfs):
    """The SHA-256s (hex) of the modules that romfs/.nrr allows; None when no
    NRR could be read there."""
    place = os.path.join(romfs, ".nrr")
    tables = []
    for file in filter(os.path.isfile, (os.path.join(place, name) for name in _inside(place)[1])):
        data, length = _start_of(file, _NRR_LIMIT)
        table = _nrr_table(data) if length <= _NRR_LIMIT else None
        if table is not None:
            tables.append(table)
    return set().union(*tables) if tables else None


def _romfs_beside(exefs):
    return os.path.join(os.path.dirname(os.path.normpath(exefs)), "romfs")


def dump_mismatch(path, exefs, version=None):
    """The first module that this dump has in another build than the profile
    wants, or None."""
    wanted = module_ids(path, version)
    listed = None
    if any(module.startswith("nro") for module, _id in wanted):
        listed = nrr_hashes(_romfs_beside(exefs))
    for module, build in wanted:
        if module.startswith("nro"):
            other = listed is not None and build not in listed
        else:
            have = nso_module_id(os.path.join(exefs, module))
            other = have is not None and not have.hex().startswith(build)
        if other:
            return module
    return None


def wrong_update(version, name=""):
    """The sentence for a dump of another update than `version`, which players
    know as `name`."""
    if not name and not version:
        return "This dump has an update in it, but the profile is made for the game without one."
    which = "version %s" % name if name else "update %d" % version
    return "This dump is not %s, the one the profile is made for." % which


def romfs_expected(path, version=None):
    """(files, bytes) of this version's whole RomFS, from its romfs_files and
    romfs_bytes; None when they are not given."""
    keys = version_keys(path, version)
    whole = tuple(_whole(keys.get(key, "")) for key in ("romfs_files", "romfs_bytes"))
    return None if None in whole else whole


def _folder_size(folder):
    """(files, bytes) in a folder and all below it."""
    count = total = 0
    for parent, _folders, names in os.walk(folder):
        count += len(names)
        for name in names:
            try:
                total += os.path.getsize(os.path.join(parent, name))
            except OSError:
                pass
    return count, total


def romfs_shortfall(path, exefs, version=None):
    """What to tell someone whose dump has a RomFS with files missing, or with
    less than 99% of the bytes it should have: an unfinished dump or copy,
    better found before anything is sent. None if it is whole, not there, or
    the version does not say what belongs in it."""
    whole = romfs_expected(path, version)
    romfs = _romfs_beside(exefs)
    if whole is None or not os.path.isdir(romfs):
        return None
    have = _folder_size(romfs)
    if have[0] >= whole[0] and have[1] >= 0.99 * whole[1]:
        return None
    return ("The romfs folder %s holds %d files (%.2f GiB), but this version has %d files (%.2f GiB). "
            "The dump is incomplete: dump or extract it again, then try again."
            % (romfs, have[0], have[1] / 2 ** 30, whole[0], whole[1] / 2 ** 30))
