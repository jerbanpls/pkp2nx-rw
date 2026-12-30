# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Copies a game's parts to the card, except its game data (sdftp_romfs.py)
and game.ini (sdftp_ini.py): code, shader pack, movies, title, and the
settings app that goes with them. Also which update of a game the console
starts, since that is a matter of folder names."""
import json
import os
import posixpath
import re
import struct
from ftplib import Error as FtpError
from pathlib import Path

import o2n_card
import o2n_profile
import sdftp_checks as checks
from card_core import CardError, digest, work_folder
from sdftp_common import (GSFOLD_NAME, MOVIES_NAME, PACK_FIX_NAME, PACK_NAME, PACK_PART_FMT,
                          PACK_PARTS, PARKED, RECEIPT_SUFFIX, RUNTIME_VERSION_NAME, SBUF_NAME, die,
                          game_folder, local_path, read_profile)

# An ExeFS: what the runtime loads, in the order it goes.
MODULES = ["main.npdm", "rtld", "main", *("subsdk%d" % n for n in range(10)), "sdk"]

PACK_MAGIC = b"O2NSHPK1"
SMALL_MAGIC = b"PKPSHPK2"  # a small pack (include/o2n/nvn_pack.h)
SMALL_SINCE = (1, 5)       # the first version of the console's part that reads them
MOVIES_MAGIC = b"O2NROVL1"


# --- the dump and its update -------------------------------------------------------

def check_dump(profile, prof):
    """Stops for a dump that the game would not start with, before anything
    changes on the card: a module cut short, another update than the
    profile's, game data with files missing."""
    exefs = os.path.expanduser(local_path(prof, "exefs"))
    for name in sorted(os.listdir(exefs)) if os.path.isdir(exefs) else []:
        cut = o2n_profile.nso_cut_short(os.path.join(exefs, name))
        if cut:
            die("%s in %s is cut short: it has %d of %d bytes. Dump or extract the game again" %
                (name, exefs, *cut))
    try:
        other = o2n_profile.dump_mismatch(profile, exefs)
    except o2n_profile.ProfileError as e:
        die(str(e))
    if other:
        die("%s Its %s is another build than module_id names." %
            (o2n_profile.wrong_update(prof["version"], prof.get("game_version")), other))
    missing = o2n_profile.romfs_shortfall(profile, exefs, prof["version"])
    if missing:
        die(missing)


def version_sub(version):
    """An update's folder in the game's folder; 0 is the base game."""
    return "updates/%d" % version if version else "base"


def card_sub(card, prof):
    """The folder of the chosen update on this card. An older release may
    have copied it under another number (earlier_version): while only that
    folder is there, in use or parked, it stays the one, so that gigabytes
    need no second copy. The runtime takes both."""
    now = version_sub(prof["version"])
    earlier = prof.get("earlier_version", "")
    if not earlier.isdigit():
        return now

    def there(sub):
        path = "%s/%s" % (game_folder(card, prof), sub)
        return card.exists(path) or card.exists(path + PARKED)

    before = version_sub(int(earlier))
    return before if not there(now) and there(before) else now


def park_updates(card, profile, prof):
    """Leaves only the chosen update's folder in use, for a profile that has
    several: the console starts the highest number it finds and takes code and
    game data apart from each other, so two would mix. The others are renamed,
    not deleted, and come back the same way. A rename that fails stops the
    copy before it sends anything."""
    if not o2n_profile.versions(profile):
        return
    game = game_folder(card, prof)
    chosen = card_sub(card, prof)
    in_use = ["base"] if "base" in card.list(game) else []
    in_use += ["updates/" + n for n in card.list(game + "/updates") if n.isdigit()]

    def rename(sub, name):
        old = "%s/%s" % (game, sub)
        try:
            card.rename(old, posixpath.join(posixpath.dirname(old), name))
        except (OSError, EOFError, FtpError, CardError) as e:
            die("cannot rename %s to %s on the card (%s)" % (old, name, e))

    for sub in in_use:
        if sub != chosen:
            ending, n = PARKED, 1
            while card.exists("%s/%s%s" % (game, sub, ending)):  # keep what was parked before
                n += 1
                ending = "%s-%d" % (PARKED, n)
            name = posixpath.basename(sub) + ending
            rename(sub, name)
            print("  parked   %s (as %s)" % (sub, name))
    if chosen not in in_use and card.exists("%s/%s%s" % (game, chosen, PARKED)):
        rename(chosen + PARKED, posixpath.basename(chosen))
        print("  restored %s" % chosen)


def push_exefs(card, exefs, game, sub):
    """The dump's code modules to an update's folder of the game `game`."""
    if game in (".", "..") or not re.fullmatch(r"[\w .()-]+", game, re.ASCII):
        die("%r cannot be the name of a game's folder" % game)
    found = [name for name in MODULES if os.path.isfile(os.path.join(exefs, name))]
    if not {"main", "main.npdm"} <= set(found):
        die("%s is not an exefs folder: it needs main and main.npdm" % exefs)
    folder = "%s/games/%s/%s/exefs" % (card.home, game, sub)
    print("ExeFS -> " + folder)
    for name in found:
        card.put(os.path.join(exefs, name), "%s/%s" % (folder, name), full=True)


# --- the shader pack and what lies beside it ------------------------------------------

def pack_parts(pack):
    """The files of a shader pack made in parts: shaders.pack, shaders.1.pack
    and so on, up to the first number that is not there."""
    stem = pack[:-len(".pack")] if pack.endswith(".pack") else pack
    files = [pack]
    for n in range(1, PACK_PARTS):
        part = "%s.%d.pack" % (stem, n)
        if not os.path.isfile(part):
            break
        files.append(part)
    return files


def need_pack(path):
    """Whether the pack is a small one; stops for a file that is no pack."""
    with open(path, "rb") as f:
        magic = f.read(len(PACK_MAGIC))
    if magic not in (PACK_MAGIC, SMALL_MAGIC):
        die("%s is not a shader pack" % path)
    return magic == SMALL_MAGIC


def pack_keys(path):
    """The shaders in a pack, by the keys of its index (nvn_pack.h): 16 bytes
    each after a head of 16 (24 in a small pack), the key first."""
    behind = 24 if need_pack(path) else 16
    with open(path, "rb") as f:
        head = f.read(behind)
        if len(head) < behind:
            die("%s is cut short: it ends inside its head" % path)
        count, = struct.unpack_from("<8xI", head)
        index = f.read(count * 16)
    if len(index) < count * 16:
        die("%s is cut short: it ends inside its index" % path)
    return {key for key, in struct.iter_unpack("<Q8x", index)}


def missing_swaps(profile, pack):
    """{new key: [old keys]} of the profile's shader_swap lines whose new shader
    is neither in the pack nor in the fix pack beside it, and all keys there."""
    lines = checks.Lines(profile)
    options, _ = checks.options_and_patches(lines)
    swaps = {}
    for m in map(checks.SWAP.fullmatch, checks.shader_swaps(lines, options)):
        swaps.setdefault(m["new"].lower(), []).append(m["old"].lower())
    if not swaps:
        return {}, set()
    files = pack_parts(pack)
    fix = os.path.join(os.path.dirname(pack), PACK_FIX_NAME)
    if os.path.isfile(fix):
        files.append(fix)
    known = set().union(*map(pack_keys, files))
    return {new: olds for new, olds in swaps.items() if int(new, 16) not in known}, known


def check_swap_targets(profile):
    """Stops when a shader_swap names a shader that no pack for the console
    has: the option would do nothing, without a word. Not checked when the
    pack is not on this computer. An edit of the game's own shader may be
    missing: a pack from before the edit stays good, the console then draws
    with the game's shader."""
    pack = os.path.expanduser(read_profile(profile).get("shader_pack", ""))
    if not os.path.isfile(pack):
        return
    lacks, known = missing_swaps(profile, pack)
    # The builder leaves these out: other versions of the game have the shader.
    idle = [new for new, olds in lacks.items() if not any(int(old, 16) in known for old in olds)]
    for new in idle:
        del lacks[new]
    if idle:
        print("%d shader replacement(s) are for shaders that this version of the game does not have."
              % len(idle))
    edits = [new for new in lacks if o2n_profile.shader_source(profile, new).endswith(".edit")]
    missing = sorted(set(lacks) - set(edits))
    if edits:
        print("%d edited shader(s) are not in this shader pack: the settings for them do nothing until "
              "they are added (Every Step, Shader Pack, Build Again: usually minutes). The game runs "
              "as before." % len(edits))
    if missing:
        print("Shaders that are not in %s: %s" % (os.path.dirname(pack), ", ".join(missing)))
        die("the shader pack is from an older version of PKP2NX: %d shader(s) that this version needs "
            "are not in it. Build the shader pack again (Every Step, Shader Pack), then copy again."
            % len(missing))


def beside_pack(prof, name, required):
    """A file in the folder of the profile's shader pack, or None."""
    path = os.path.join(os.path.dirname(os.path.expanduser(prof.get("shader_pack", ""))), name)
    if os.path.isfile(path):
        return path
    if required:
        die("no %s next to the profile's shader_pack" % path)
    return None


def push_table(card, prof, name, magic, row, what, required):
    """A table beside the pack: 16 bytes of head and rows of `row` bytes."""
    path = beside_pack(prof, name, required)
    if not path:
        return
    with open(path, "rb") as f:
        table = f.read()
    if not table.startswith(magic) or len(table) < 16 or (len(table) - 16) % row:
        die("%s is not %s" % (path, what))
    card.put_bytes(table, "%s/%s" % (game_folder(card, prof), name))


def push_sbuf(card, prof, required=False):
    push_table(card, prof, SBUF_NAME, b"O2NSBUF1", 48,
               "a storage slot table (tools/host/o2n_shpack.py --sbuf-table)", required)


def push_gsfold(card, prof, required=False):
    push_table(card, prof, GSFOLD_NAME, b"O2NGSFD1", 128,
               "a geometry shader fold table (tools/shaders/o2n_gsfold.py)", required)


def push_fix(card, prof, required=False):
    """The fix pack, whose shaders count before the pack's. When this computer
    has none (any more), the console's copy goes: it is older than the pack."""
    path = beside_pack(prof, PACK_FIX_NAME, required)
    target = "%s/%s" % (game_folder(card, prof), PACK_FIX_NAME)
    if path:
        need_pack(path)
        # Checked in full: one shader made again leaves the size as it was.
        card.put(path, target, full=True)
    elif card.remove(target):
        print("  removed  %s (this computer has none)" % target)


def goes_back_to(card, running):
    """The (major, minor) of the version that Undo or PKP2NX Rescue on the
    console would bring back in place of the running one, by its build ID; None:
    they have none for it. The kit of an update stays after Keep, until the next
    update (src/settings/rescue.cpp). (0, 0): a version that cannot be told."""
    kit = posixpath.dirname(card.home) + "/PKP2NX-Rescue/"
    words = (card.read(kit + "inventory") or b"").decode("ascii", "replace").split()
    if len(words) < 8 or words[7] != running:
        return None
    found = re.search(rb"PKP2NX PKP(\d+)\.(\d+)", card.read(kit + "original-1.bin") or b"")
    return (int(found[1]), int(found[2])) if found else (0, 0)


def small_pack_waits(card, prof, other_game=False):
    """Why this card should keep its shader pack for now, or None. A version of
    the console's part from before small packs draws nothing with one, and what
    runs is known only from its last start. So the card gets a small pack once
    a version that reads it has run, and nothing there brings an older one back. A card
    without a pack gets it at once: the title comes with the same copy.
    other_game: the card's pack is of another version of the game. It is no good
    to an older version of the console's part either, so Rescue does not count."""
    folder = game_folder(card, prof)
    if card.size("%s/%s" % (folder, PACK_NAME)) is None:
        return None
    first = "PKP%d.%d" % SMALL_SINCE
    start = "Install the new version on the console, start the game once, then copy again."
    said = (card.read(folder + "/logs/" + RUNTIME_VERSION_NAME) or b"").decode("utf-8", "replace")
    found = re.fullmatch(r"\D*(\d+)\.(\d+)\S* ([0-9a-f]{16})\s*", said)
    if not found or (int(found[1]), int(found[2])) < SMALL_SINCE:
        return "The game on the console last ran with a version from before %s. %s" % (first, start)
    code = "/atmosphere/contents/%016x/exefs/main" % prof["title_id"]
    module = card.read(code)
    if module is not None and module[0x40:0x48].hex() != found[3]:
        return "The version on the console has not run yet. " + start
    before = None if other_game else goes_back_to(card, found[3])
    if before and before < SMALL_SINCE:
        return ("PKP2NX Rescue on the console can still bring back a version from before %s, which "
                "cannot read the new pack. It can be copied after the next update." % first)
    return None


def push_pack(card, prof, remade=False, other_game=False):
    """The shader pack with all that belongs to it. remade: not the one copied
    before. A shader made again can leave its size and most bytes as they were."""
    parts = pack_parts(os.path.expanduser(local_path(prof, "shader_pack")))
    names = [PACK_NAME] + [PACK_PART_FMT % n for n in range(1, PACK_PARTS)]
    folder = game_folder(card, prof)
    if any([need_pack(path) for path in parts]):
        card.pack_waits = small_pack_waits(card, prof, other_game)
        if card.pack_waits:
            print("  kept     %s/%s as it is. %s" % (folder, PACK_NAME, card.pack_waits))
            if beside_pack(prof, PACK_FIX_NAME, False):  # every version reads it
                push_fix(card, prof)
            return
    for path, name in zip(parts, names):
        need_pack(path)
        card.put(path, "%s/%s" % (folder, name), remade=remade)
    push_sbuf(card, prof)
    push_gsfold(card, prof)
    push_fix(card, prof)
    for name in names[len(parts):]:  # the runtime would still read them
        if card.remove("%s/%s" % (folder, name)):
            print("  removed stale %s" % name)


def push_movies(card, prof):
    path = os.path.expanduser(prof["movie_pack"])
    try:
        with open(path, "rb") as f:
            ours = f.read(len(MOVIES_MAGIC)) == MOVIES_MAGIC
    except OSError as e:
        die("cannot read the profile's movie_pack %s (%s)" % (path, e))
    if not ours:
        die("%s is not a RomFS overlay pack (tools/host/o2n_movies.py)" % path)
    card.put(path, "%s/%s" % (game_folder(card, prof), MOVIES_NAME))


# --- the title and the settings app -------------------------------------------------------

def built_title(repo, profile):
    """(the title file `make game` built, its name without .nsp, its title ID)."""
    prof = read_profile(profile)
    path = o2n_profile.nsp_path(repo, prof["name"], prof["folder"])
    if not os.path.isfile(path):
        die("%s not found; run 'make game PROFILE=%s'" % (path, profile))
    return path, o2n_profile.title_name(prof["name"], prof["folder"]), prof["title_id"]


def receipt_text(title):
    """What <Name>.install.ini beside a copied title says: that this app packed
    it, and how to tell that it is whole. The settings app installs no file
    without one (o2n_receipt_load in include/o2n/config.h reads it)."""
    path, name, title_id = title
    size = os.path.getsize(path)
    with open(path, "rb") as f:
        sha = digest(f, 0, size)
    try:
        with open(path + ".json", encoding="utf-8") as f:
            note = json.load(f)
        version = str(note.get("version") or "") if isinstance(note, dict) else ""
    except (OSError, ValueError):
        version = ""  # packed before versions were noted
    return ("# With this file, the PKP2NX app on the console can install the title beside it.\n"
            "file = %s.nsp\nsize = %d\nsha256 = %s\ntitle_id = %016x\nversion = %s\n"
            % (name, size, sha, title_id, version)).encode()


def receipt_path(card, title):
    return "%s/install/%s%s" % (card.home, title[1], RECEIPT_SUFFIX)


def receipt_there(card, title):
    """Whether the card has the receipt of just this title."""
    return card.read(receipt_path(card, title)) == receipt_text(title)


def push_title(card, title):
    """The title, and then its receipt: one that is there vouches for a file
    that was compared in full. After a cut the old receipt no longer fits the
    new file, and the settings app says to copy again."""
    receipt = receipt_text(title)
    card.put(title[0], "%s/install/%s.nsp" % (card.home, title[1]), full=True)
    card.put_bytes(receipt, receipt_path(card, title))


def push_settings_app(card, repo):
    """The Rescue app and then the settings app, from one build. False when
    neither is built. A build with files missing or mixed stops the copy, and
    what the console has stays."""
    import o2n_payload
    build = Path(repo) / "build"
    if not any((build / name).exists() for name in o2n_payload.NAMES[1:]):
        return False
    try:
        o2n_payload.verify(build)
    except (OSError, ValueError) as e:
        raise CardError("Fetch or rebuild the complete Switch toolkit. %s" % e) from e
    app, target = str(build / "PKP2NX.nro"), card.home + "/PKP2NX.nro"
    o2n_card.put_rescue(card, str(build / "PKP2NX-Rescue.nro"))
    card.put(app, target, full=True)
    if not card.same(app, 0, os.path.getsize(app), target, True):
        raise CardError("Settings failed final verification")
    retire_old_settings(card)
    return True


def retire_old_settings(card):
    """Moves the settings app of old setups, Ounce2NX.nro, out of the Homebrew
    Menu to updates/retired/ on the card. Where it is now, or None when there
    was none."""
    old = card.home + "/Ounce2NX.nro"
    if not card.exists(old):
        return None
    folder = card.home + "/updates/retired"
    card.mkdirs(folder)
    kept, n = folder + "/Ounce2NX.nro", 0
    while card.exists(kept):
        n += 1
        kept = "%s/Ounce2NX-%d.nro" % (folder, n)
    try:
        card.rename(old, kept)
    except CardError:
        copy_over(card, old, kept)  # USB on Windows renames only inside a folder
    print("  old settings app Ounce2NX.nro kept as %s" % kept)
    return kept


def copy_over(card, old, new):
    """Moves a file on the card by way of this computer; the old one goes
    only after the new one was read back."""
    with work_folder("o2n-retire-") as tmp:
        local = os.path.join(tmp, "app.nro")
        card.get(old, local)
        card.put(local, new, full=True)
        if not card.same(local, 0, os.path.getsize(local), new, True):
            raise CardError("The old settings app did not copy to %s" % new)
        card.remove(old)
