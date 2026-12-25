#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Makes the title a game is started with: one installable <Name>.nsp per game.

  pack-game.py new <exefs dir> <name> <folder> [profile folder]
      starts a profile for a game (default place: games/<folder>) with a
      title ID of its own, and a local.ini that names the dump
  pack-game.py pack <profile folder or .ini>
      packs build/games/<name>.nsp, or <O2N_OUTPUT>/titles/<name>.nsp when
      O2N_OUTPUT is set; build/pkp2nx-game.nso must be there (make)

What goes into the NSP is ours: the runtime, its npdm, and a NACP with the
title's name, ID and icon. The game stays on the SD card, in
/switch/pkp2nx/games/<folder>/ (scripts/sdftp.py push-game puts it there).

The profile says what the title is like. docs/profile.md describes its keys;
the ones read here are:

  name, folder, title_id    must be given. The console files save data under
                            the title ID, so it never changes
  author, display_version   shown on the console. Without a display_version
                            the game's own (game_version) is shown, or else
                            the runtime's
  icon                      256x256 JPEG (local.ini). Left out, a fitting
                            icon.jpg beside the dump; "none": no icon
  exefs, version, module_id the dump, and which build of the game it must be
  save_size, save_journal_size, save_size_max, save_journal_size_max
                            bytes of account save data, and how far the game
                            may extend it. Only for a dump without
                            control.nacp, which has the game's own sizes. The
                            console takes them once, when it makes the save
  local_comm_id             up to 8 hex IDs, separated by commas, that the
                            title may use for local wireless; the title ID if
                            left out. The console refuses a network under any
                            other ID
  all_languages             on (default) or off: list every console language

Settings: O2N_KEYS (key file, default ~/.switch/prod.keys), O2N_HACBREWPACK
(the packer), O2N_STOCK_UAM=1 (pack a runtime without upscalers).
"""
import contextlib
import hashlib
import json
import os
import re
import secrets
import shutil
import struct
import subprocess
import sys
from pathlib import Path

_HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(_HERE)
sys.path.insert(0, _HERE)
import o2n_nso  # noqa: E402
import o2n_profile  # noqa: E402

# Title IDs an application may have; the low 13 bits belong to its updates
# and add-ons.
FIRST_APPLICATION, LAST_APPLICATION = 0x0100000000010000, 0x01FFFFFFFFFFFFFF
ADDON_BITS = 13
FOLDER_NAME = re.compile(r"[A-Za-z0-9._\-]{1,64}")
AUTHOR = "Ounce2NX"  # of a profile that names nobody


def die(msg):
    # Printed rather than raised: the desktop app shows the last line of stderr.
    sys.stderr.write("pack-game: %s\n" % msg)
    sys.exit(1)


# --- the NACP: what the console knows about a title (libnx, NacpStruct) ---

NACP_SIZE = 0x4000
TITLE_SLOT, TITLE_SLOTS = 0x300, 16   # name and author, one slot per language
NACP_SUPPORTED_LANGUAGES = 0x302C     # one bit per slot
NACP_VIDEO_CAPTURE = 0x3035
NACP_PRESENCE_GROUP = 0x3038          # by default the title ID
NACP_SAVE_OWNER = 0x3078              # the title whose save data it is
NACP_LOCAL_COMM_ID = 0x30B0           # eight 64-bit IDs
LOCAL_COMM_IDS = 8
# Account save data: the profile key of each size and where it is kept.
_SAVE_FIELDS = {
    "save_size": 0x3080,
    "save_journal_size": 0x3088,
    "save_size_max": 0x3148,
    "save_journal_size_max": 0x3150,
}
SAVE_KEYS, SAVE_OFFSETS = tuple(_SAVE_FIELDS), tuple(_SAVE_FIELDS.values())
SAVE_UNIT = 0x4000


def _save_sizes(nacp):
    return [struct.unpack_from("<q", nacp, at)[0] for at in SAVE_OFFSETS]


def _wants_all_languages(prof):
    choice = prof.get("all_languages", "on")
    if choice not in ("on", "off"):
        die("all_languages must be on or off (got %r)" % choice)
    return choice == "on"


def fix_nacp(path, tid, prof):
    """Finishes the NACP that nacptool wrote for title `tid`; returns the
    four save sizes it ends up with, in SAVE_KEYS order."""
    file = Path(path)
    nacp = bytearray(file.read_bytes())

    # nacptool takes 16 characters as hex and does not know "0x": with one,
    # the ID comes out shifted and the save data would belong to nobody.
    for what, at in (("save data owner", NACP_SAVE_OWNER), ("presence group", NACP_PRESENCE_GROUP)):
        written, = struct.unpack_from("<Q", nacp, at)
        if written != tid:
            die("nacptool wrote %s %016x, not the title ID %016x" % (what, written, tid))

    wanted = prof.get("game_saves") or [prof.get(key) for key in SAVE_KEYS]
    for at, size in zip(SAVE_OFFSETS, wanted):
        if size:
            struct.pack_into("<q", nacp, at, size)

    # A game is told the console's language only if its title lists it, and
    # nacptool leaves five out (Portuguese, Korean, Chinese): such a console
    # got the game in English. Each language also needs its name slot filled.
    if _wants_all_languages(prof):
        struct.pack_into("<I", nacp, NACP_SUPPORTED_LANGUAGES, 2 ** TITLE_SLOTS - 1)
        nacp[:TITLE_SLOT * TITLE_SLOTS] = nacp[:TITLE_SLOT] * TITLE_SLOTS

    # Recording is possible once the title brings memory for it, which the
    # runtime does only with its video_capture setting on. (0 would forbid it,
    # 2 take the memory from the game at every start.)
    nacp[NACP_VIDEO_CAPTURE] = 1

    ids = prof.get("local_comm_ids") or [tid]
    struct.pack_into("<%dQ" % len(ids), nacp, NACP_LOCAL_COMM_ID, *ids)
    file.write_bytes(nacp)
    listed = struct.unpack_from("<%dQ" % LOCAL_COMM_IDS, nacp, NACP_LOCAL_COMM_ID)
    print("nacp: local communication id " + " ".join("%016x" % i for i in listed if i))
    return tuple(_save_sizes(nacp))


# --- the icon ---

ICON_MAX = 0x20000  # bytes
ICON_SIDE = 256
CONVERT = ("magick <in> -resize 256x256^ -gravity center -extent 256x256 -strip "
           "-interlace none -quality 92 <out>.jpg")
JPEG_START, JPEG_END, JPEG_SCAN = 0xD8, 0xD9, 0xDA
JPEG_BARE = {0x01, JPEG_START, *range(0xD0, 0xD8)}  # markers without a length
JPEG_FRAMES = set(range(0xC0, 0xD0)) - {0xC4, 0xC8, 0xCC}
JPEG_PROGRESSIVE = (0xC2, 0xC6, 0xCA, 0xCE)


def _frame_problem(data):
    """icon_problem for the picture itself: finds the frame header."""
    at = 2
    while at + 4 <= len(data):
        lead, marker = data[at], data[at + 1]
        if lead != 0xFF:
            return "a broken JPEG (no marker at byte %d)" % at
        if marker in (JPEG_END, JPEG_SCAN):
            break
        if marker in JPEG_FRAMES:
            if marker != 0xC0:
                kind = ", progressive" if marker in JPEG_PROGRESSIVE else ""
                return "not a baseline JPEG (frame type 0x%02x%s)" % (marker, kind)
            if len(data) < at + 9:
                return "a JPEG that ends in the middle of its frame header"
            height, width = struct.unpack_from(">2H", data, at + 5)
            if width == height == ICON_SIDE:
                return None
            return "%dx%d, not 256x256" % (width, height)
        if marker == 0xFF:  # padding
            at += 1
        elif marker in JPEG_BARE:
            at += 2
        else:
            at += 2 + int.from_bytes(data[at + 2:at + 4], "big")
    return "a JPEG without a frame header"


def icon_problem(data):
    """What keeps the home screen from showing this picture, or None. It
    is only known to show what Nintendo's titles carry: baseline JPEG,
    256x256, at most 128 KiB."""
    if len(data) > ICON_MAX:
        return "%d bytes, more than the %d the console takes" % (len(data), ICON_MAX)
    if not data.startswith(b"\xff\xd8"):
        return "not a JPEG"
    return _frame_problem(data)


# --- reading the profile ---

def _number(prof, key):
    try:
        return int(prof[key], 0)
    except ValueError:
        die("%s is not a number: %r" % (key, prof[key]))


def _check_saves(prof):
    """Turns the save keys into numbers the console will take."""
    for key in filter(prof.get, SAVE_KEYS):
        size = prof[key] = _number(prof, key)
        if size <= 0 or size % SAVE_UNIT:
            die("%s must be a positive multiple of 0x4000 (got 0x%x)" % (key, size))
    for key in ("save_size", "save_journal_size"):
        now, most = prof.get(key), prof.get(key + "_max")
        if now and most and most < now:
            die("%s_max 0x%x is less than %s 0x%x" % (key, most, key, now))


def _comm_ids(text):
    ids = [part for part in map(str.strip, text.split(",")) if part]
    if len(ids) > LOCAL_COMM_IDS:
        die("local_comm_id holds %d ids, at most 8" % len(ids))
    try:
        return [int(part, 16) % 2 ** 64 for part in ids]
    except ValueError:
        die("local_comm_id is not a list of hex numbers: %r" % text)


def read_profile(path):
    """The profile's keys, checked. Added: local_ini, the file to name for
    this machine's paths, and local_comm_ids."""
    prof = {}
    try:
        for _where, line in o2n_profile.lines(path):
            key, _, value = line.partition("=")
            prof[key.strip()] = o2n_profile.value_of(key.strip(), value)
    except o2n_profile.ProfileError as e:
        die(str(e))
    for key in ("name", "folder", "title_id"):
        if not prof.get(key):
            die("profile %s has no %s" % (path, key))
    folder = prof["folder"]
    if folder in (".", "..") or not FOLDER_NAME.fullmatch(folder):
        die("folder may only use letters, digits and ._- (got %r)" % folder)
    prof["title_id"] = _number(prof, "title_id")
    prof["version"] = _number(prof, "version") if prof.get("version") else 0
    _check_saves(prof)
    prof["local_comm_ids"] = _comm_ids(prof.get("local_comm_id", ""))
    prof["local_ini"] = o2n_profile.where_local(path)
    return prof


# --- the dump ---

def _bytes_of(path):
    """What a file holds; None if it cannot be read."""
    try:
        return Path(path).read_bytes()
    except OSError:
        return None


def game_program_id(exefs):
    """The game's own program ID, out of the dump's main.npdm; or None."""
    npdm = _bytes_of(os.path.join(exefs, "main.npdm")) or b""
    if len(npdm) < 0x80 or not npdm.startswith(b"META"):
        return None
    aci, = struct.unpack_from("<I", npdm, 0x70)
    if npdm[aci:aci + 4] != b"ACI0":
        return None
    return struct.unpack_from("<Q", npdm, aci + 0x10)[0]


def title_id_problem(tid, exefs):
    """Why a title cannot have this ID, or None: it must be an application,
    and not the game itself."""
    if not FIRST_APPLICATION <= tid <= LAST_APPLICATION:
        return "applications have IDs from %016x to %016x" % (FIRST_APPLICATION, LAST_APPLICATION)
    if tid & (1 << ADDON_BITS) - 1:
        return "the last %d bits of an application's ID are 0" % ADDON_BITS
    if exefs and tid == game_program_id(exefs):
        return "this is the game itself; the title needs an ID of its own"
    return None


def dump_problem(path, prof):
    """Why the profile's patches do not fit the dump's code (module_id), or None."""
    try:
        module = o2n_profile.dump_mismatch(path, os.path.expanduser(prof["exefs"]))
    except o2n_profile.ProfileError as e:
        return str(e)
    which = o2n_profile.wrong_update(prof["version"], prof.get("game_version"))
    return module and "%s Its %s is another build than module_id names." % (which, module)


def check_profile(path, prof):
    """The title and the dump that a profile names must go together."""
    why = title_id_problem(prof["title_id"], prof.get("exefs"))
    if why:
        die("title_id %016x: %s" % (prof["title_id"], why))
    if prof.get("exefs"):
        why = dump_problem(path, prof)
        if why:
            die(why)
    else:
        # Fine: `new` picked an ID that is not the game's, and that one is
        # the same in every dump.
        print("pack-game: %s names no exefs, so nobody checks that title_id is not the game's own"
              % prof["local_ini"])


def dump_dirs(exefs):
    """Where files that came with a dump may lie: the dump's own folder
    (<root> of <root>/base/exefs and <root>/updates/<n>/exefs), then the
    folder exefs is in. That one counts only with a romfs in it as well: a
    dump, not Downloads."""
    if not exefs:
        return []
    place = os.path.abspath(os.path.expanduser(exefs)).rstrip("/\\")
    parent = os.path.dirname(place)
    above, name = os.path.split(parent)
    found = []
    if name == "base":
        found.append(above)
    elif name.isdigit() and os.path.basename(above) == "updates":
        found.append(os.path.dirname(above))
    if os.path.isdir(os.path.join(parent, "romfs")):
        found.append(parent)
    return found


def _beside_dump(exefs, name):
    """(path, content) of each readable file of this name in dump_dirs."""
    for folder in dump_dirs(exefs):
        path = os.path.join(folder, name)
        content = _bytes_of(path)
        if content is not None:
            yield path, content


def dump_saves(exefs):
    """(the game's four save sizes, the file they are from): its control
    data, which o2n_nup.py leaves beside a dump as control.nacp. (None, None)
    without one."""
    for path, nacp in _beside_dump(exefs, "control.nacp"):
        if len(nacp) != NACP_SIZE:
            die("%s is %d bytes, not a game's control data (%d)" % (path, len(nacp), NACP_SIZE))
        sizes = _save_sizes(nacp)
        now, most = sizes[:2], sizes[2:]
        good = min(now) > 0 and all(size >= 0 and size % SAVE_UNIT == 0 for size in sizes)
        if not good or any(m and m < n for n, m in zip(now, most)):
            die("%s holds save sizes the console would refuse: %s"
                % (path, ", ".join("%s 0x%x" % pair for pair in zip(SAVE_KEYS, sizes))))
        return sizes, path
    return None, None


def dump_icon(exefs):
    """The icon.jpg beside a dump, if the home screen takes it as it is; else
    None. (The desktop app converts other pictures.)"""
    fitting = (path for path, data in _beside_dump(exefs, "icon.jpg") if icon_problem(data) is None)
    return next(fitting, None)


# --- the runtime and the tools ---

def sha256_of(path):
    """A file's SHA-256 in hex; "unreadable" if it is."""
    content = _bytes_of(path)
    return "unreadable" if content is None else hashlib.sha256(content).hexdigest()


def icon_stamp(icon):
    """How <name>.nsp.json remembers an icon: its SHA-256; None for no icon."""
    return sha256_of(icon) if icon else None


def runtime_version():
    header = Path(REPO, "include", "o2n", "version.h").read_text()
    return next(iter(re.findall(r'O2N_VERSION\s+"([^"]+)"', header)), "0.0.0")


def shown_version(prof):
    """The title's version on the console; the runtime's if the profile has none."""
    return prof.get("display_version") or prof.get("game_version") or runtime_version()


NO_UPSCALERS = (
    "%s has no upscalers, because our uam was not there when it was made: run "
    "scripts/build-shader-tools.sh --uam-only and then 'make'. O2N_STOCK_UAM=1 packs it as it is")


def check_runtime(nso):
    """The runtime must be there, and not lack its upscalers by accident."""
    if not os.path.isfile(nso):
        die("%s not found; run 'make'" % nso)
    try:
        lacking = o2n_nso.built_with_stock_uam(nso)
    except (OSError, ValueError) as e:
        die("cannot read the runtime %s (%s)" % (nso, e))
    if lacking and os.environ.get("O2N_STOCK_UAM") != "1":
        die(NO_UPSCALERS % nso)


def host_tool(name, devkitpro=True):
    """Where a program is: ours in external/bin, else on the PATH, else
    (`devkitpro`) in devkitPro. The place it should be if it is nowhere."""
    windows = os.name == "nt"
    program = name + ".exe" if windows else name
    ours = os.path.join(REPO, "external", "bin", program)
    if os.path.isfile(ours):
        return ours
    installed = shutil.which(name)
    if installed:
        return installed
    if not devkitpro:
        return ours
    home = os.environ.get("DEVKITPRO") or ("C:\\devkitPro" if windows else "/opt/devkitpro")
    return os.path.join(home, "tools", "bin", program)


def _find_packer():
    packer = os.environ.get("O2N_HACBREWPACK") or host_tool("hacbrewpack", devkitpro=False)
    if os.name == "nt" and not os.path.isfile(packer) and os.path.isfile(packer + ".exe"):
        packer += ".exe"
    if not os.access(packer, os.X_OK):
        packer = shutil.which("hacbrewpack")
    if not packer:
        die("hacbrewpack not found. Run scripts/build-hacbrewpack.sh, or name yours in O2N_HACBREWPACK")
    return packer


def _find_keys():
    chosen = o2n_profile.user_path(os.environ.get("O2N_KEYS"))
    keys = Path(chosen) if chosen else Path.home() / ".switch" / "prod.keys"
    if not keys.is_file():
        die("there is no key file %s. Dump the keys of your own console, and name the file in "
            "O2N_KEYS" % keys)
    return str(keys)


def _packer_reads(line):
    """False for a key of 34 hex digits."""
    text = line.strip()
    return text.startswith("#") or not re.fullmatch(r"[^=]*=\s*[0-9a-fA-F]{34}", text)


def packer_keys(keys, copy):
    """The key file to give hacBrewPack. Newer dumping tools add keys of 34
    hex digits (Switch 2: a flag byte after the key), over which it gives up:
    then `copy` is written without those lines. The keys are the owner's own
    and stay on this computer."""
    with open(keys, encoding="utf-8", errors="replace") as f:
        every = f.readlines()
    usable = [line for line in every if _packer_reads(line)]
    if len(usable) == len(every):
        return keys
    with open(copy, "w", encoding="utf-8") as f:
        f.writelines(usable)
    return copy


def run(argv):
    """Runs a tool to its end; what it prints is shown only if it fails."""
    hidden = {"creationflags": subprocess.CREATE_NO_WINDOW} if os.name == "nt" else {}
    done = subprocess.run(argv, capture_output=True, encoding="utf-8", errors="replace", **hidden)
    if done.returncode:
        sys.stderr.write(done.stdout + done.stderr)
        die("%s failed (exit %d)" % (os.path.basename(argv[0]), done.returncode))


# --- new ---

NEW_PROFILE = """\
# What PKP2NX has to know about this game. docs/profile.md explains the keys.
name = {name}
folder = {folder}
# Never change this: the console files the player's save under it.
title_id = 0x{tid:016x}
# The update of the game that this is for; 0 is the game without one.
version = {version}
author = {author}
"""


def _write_text(path, text):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


@contextlib.contextmanager
def _whole(path):
    """The name to write under for a file that takes its own only when all of it
    is there: a title cut short by a full drive would pass for a built one."""
    part = path + ".part"
    try:
        yield part
        os.replace(part, path)
    except OSError as e:
        with contextlib.suppress(OSError):
            os.unlink(part)
        die("cannot write %s (%s). Make room on that drive, then build the title again"
            % (path, e.strerror or e))


def _fresh_title_id(not_this):
    """A random application ID, but not the game's own."""
    while True:
        tid = 0x01 << 56 | secrets.randbits(48 - ADDON_BITS) << ADDON_BITS
        if tid >= FIRST_APPLICATION and tid != not_this:
            return tid


def _start_local(file, exefs):
    """A new local.ini that names the dump. One that is there stays."""
    if os.path.exists(file):
        return
    try:
        text = o2n_profile.local_from_template(exefs)
    except (OSError, o2n_profile.ProfileError) as e:
        die("cannot write %s from the template (%s)" % (file, e))
    _write_text(file, text)


def cmd_new(dump, name, folder, place=None, *_more):
    exefs = os.path.abspath(dump)
    place = os.path.join(REPO, "games", folder) if place is None else place
    profile = os.path.join(place, o2n_profile.PROFILE_NAME)
    local = o2n_profile.where_local(profile)
    if not FOLDER_NAME.fullmatch(folder):
        die("folder may only use letters, digits and ._- (got %r)" % folder)
    if not os.path.isfile(os.path.join(exefs, "main.npdm")):
        die("%s has no main.npdm in it, so it is not the exefs folder of a dump" % exefs)
    if os.path.exists(profile):
        die("%s is there already, and is left as it is. Keep its title_id: the console "
            "files the player's save under it. To build from this dump with "
            "it, copy games/local.ini.template to %s and set exefs there" % (profile, local))

    os.makedirs(os.path.join(place, o2n_profile.PATCH_DIR), exist_ok=True)
    wanted = {"name": name, "folder": folder, "author": AUTHOR,
              "tid": _fresh_title_id(game_program_id(exefs)),
              "version": o2n_profile.dump_version(exefs) or 0}
    _write_text(profile, NEW_PROFILE.format(**wanted))
    _start_local(local, exefs)
    print("pack-game: wrote %s and %s (title_id %016x)" % (profile, local, wanted["tid"]))


# --- pack ---

def _write_npdm(work, folder, tid):
    """exefs/main.npdm: config/game.npdm.json with this title's name and ID."""
    npdm = json.loads(Path(REPO, "config", "game.npdm.json").read_text(encoding="utf-8"))
    npdm["name"] = re.sub(r"[^\w.\-]", "", folder, flags=re.A)[:15] or "pkp2nx-game"
    npdm.update(dict.fromkeys(
        ("program_id", "program_id_range_min", "program_id_range_max"), "0x%016X" % tid))
    source = os.path.join(work, "npdm.json")
    _write_text(source, json.dumps(npdm, indent=2))
    run([host_tool("npdmtool"), source, os.path.join(work, "exefs", "main.npdm")])


def _write_nacp(work, prof):
    """control/control.nacp: name, author, version, save sizes."""
    nacp = os.path.join(work, "control", "control.nacp")
    run([host_tool("nacptool"), "--create", prof["name"], prof.get("author") or AUTHOR,
         shown_version(prof), nacp, "--titleid=%016x" % prof["title_id"]])
    prof["game_saves"], control = dump_saves(prof.get("exefs"))
    sizes = fix_nacp(nacp, prof["title_id"], prof)
    whose = "the game's own, " + control if control else "the profile"
    print("pack-game: account save data 0x%x bytes, journal 0x%x; the game may grow them to "
          "0x%x and 0x%x (%s)" % (*sizes, whose))


def _choose_icon(prof):
    """The picture for the title: the profile's or the dump's; None for no icon."""
    icon = prof.get("icon")
    if icon == "none":  # taken away in the desktop app: not the dump's either
        return None
    if not icon:
        icon = dump_icon(prof.get("exefs"))
        if icon:
            print("pack-game: no icon chosen; using the dump's own: %s" % icon)
    return icon


def _place_icon(work, icon):
    """Puts the icon into control/, in the one language that stands for all."""
    picture = _bytes_of(icon)
    if picture is None:
        die("cannot read the icon %s" % icon)
    why = icon_problem(picture)
    if why:
        die("icon %s is %s; convert it, for example: %s" % (icon, why, CONVERT))
    Path(work, "control", "icon_AmericanEnglish.dat").write_bytes(picture)


# hacBrewPack's options and the folders of the work folder that go with them.
PACKER_FOLDERS = {"--exefsdir": "exefs", "--controldir": "control", "--nspdir": "nsp",
                  "--tempdir": "tmp", "--ncadir": "nca", "--backupdir": "backup"}


def _make_nsp(packer, keys, work, tid):
    """Runs hacBrewPack over the work folder; returns the NSP it made."""
    ident = "%016x" % tid
    command = [packer, "-k", packer_keys(keys, os.path.join(work, "prod.keys")),
               "--titleid", ident, "--noromfs", "--nologo"]
    for option, name in PACKER_FOLDERS.items():
        command += [option, os.path.join(work, name)]
    run(command)
    made = list(Path(work, "nsp").glob("*.nsp"))
    if len(made) != 1:
        die("hacbrewpack made %d NSPs, not one" % len(made))
    nsp = made[0]
    if ident not in nsp.name.lower():
        die("hacbrewpack named its NSP %s, not after title %s" % (nsp.name, ident))
    return nsp


@contextlib.contextmanager
def _work_folder(place):
    """An empty folder with the packer's folders in it. It goes away at the end;
    after a failure it stays, to look into, until the next run."""
    shutil.rmtree(place, ignore_errors=True)
    for name in PACKER_FOLDERS.values():
        os.makedirs(os.path.join(place, name))
    yield place
    shutil.rmtree(place, ignore_errors=True)


def cmd_pack(profile):
    prof = read_profile(profile)
    check_profile(profile, prof)
    nso = os.path.join(REPO, "build", "pkp2nx-game.nso")
    check_runtime(nso)
    packer, keys = _find_packer(), _find_keys()

    title = o2n_profile.nsp_path(REPO, prof["name"], prof["folder"])
    with _work_folder(os.path.join(os.path.dirname(title), "work-" + prof["folder"])) as work:
        _write_npdm(work, prof["folder"], prof["title_id"])
        main_module = os.path.join(work, "exefs", "main")
        shutil.copyfile(nso, main_module)
        # Of the copy, so that it is the hash of what the title really holds.
        runtime = sha256_of(main_module)
        _write_nacp(work, prof)
        icon = _choose_icon(prof)
        if icon:
            _place_icon(work, icon)
        print("pack-game: packing %(name)s (title %(title_id)016x)" % prof)
        made = _make_nsp(packer, keys, work, prof["title_id"])
        with _whole(title) as part:
            shutil.copyfile(made, part)
        # Lets the desktop app tell when the title has to be built again, and
        # the console's receipt (sdftp_game.py) name the version.
        with _whole(title + ".json") as part:
            _write_text(part, json.dumps({"icon": icon_stamp(icon), "runtime": runtime,
                                          "version": runtime_version()}))
    print("pack-game: " + title)


# Each command: what does it, its words, and how many it needs and takes at most.
COMMANDS = {
    "new": (cmd_new, "<exefs dir> <name> <folder> [profile folder]", 3, None),
    "pack": (cmd_pack, "<profile>", 1, 1),
}


def main():
    name, *words = sys.argv[1:] or [None]
    if name not in COMMANDS:
        sys.stdout.write(__doc__)
        sys.exit(2)
    run_command, usage, least, most = COMMANDS[name]
    if len(words) < least or (most is not None and len(words) > most):
        die("usage: %s %s" % (name, usage))
    run_command(*words)


if __name__ == "__main__":
    main()
