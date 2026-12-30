#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""sdftp.py: copies PKP2NX, games and logs between this computer and the console's SD card.

usage: sdftp.py [--via WAY] [--tmp DIR] <command> ...

WAY is how the card is reached; without --via it is O2N_VIA, else ftp:
  ftp        the FTP app of the console
  usb        the USB file transfer (MTP) app of the console
  a folder   the card in a card reader, by the folder it is mounted at
  a URI      another place for gio, such as mtp://... or file:///... (Linux)
The FTP app's address comes from the environment (scripts/env.sh reads .env):
O2N_FTP_HOST (or O2N_DEVICE_IP), O2N_FTP_PORT (5000), O2N_FTP_USER (anonymous)
and O2N_FTP_PASS (empty).

A copy changes only /switch/pkp2nx on the card (/switch/ounce2nx on a setup the
game has not renamed yet) and the Rescue app's folder. Each file arrives under
the name <name>.part, is compared with the one here, and then takes its place;
what the card has already is not sent. Stop a copy at any time and start it
again: over FTP it goes on in the middle of a file, over USB with the file it
was at. --tmp names a folder with room for whole files, needed over USB for big
files and full checks. <profile> is a game's folder, such as games/pokopia.

A game to the card:
  push-game <profile>          everything but the game data: code, game.ini,
                               shader and movie pack, the title for install/,
                               the settings app. A pack missing here is left out
  push-romfs <profile> [--full] [--pack]
                               the game data next to the dump's exefs, and its
                               add-on content. --full compares every byte;
                               --pack sends a few big files instead of many
                               (always done above 32768 files)
  push-aoc <profile> [--full]  only the add-on content (DLC): aoc/<ID>/romfs
                               beside the dump
  push-code <profile>          only the code (ExeFS)
  push-ini <profile>           only game.ini, made from the profile
  push-nsp <profile>           only the title that `make game` built
  push-pack <profile>          only the shader pack: its parts, tables, fix pack
  push-fix <profile>           only shaders.fix.pack, rebuilt shaders that count
                               before the pack's
  push-sbuf <profile>          only shaders.sbuf (tools/host/o2n_shpack.py)
  push-gsfold <profile>        only shaders.gsfold (tools/shaders/o2n_gsfold.py)
  push-movies <profile>        only the movie pack (tools/host/o2n_movies.py)
  push-exefs <exefs folder> <game> [update]
                               the code of any dump, without a profile
  stage-romfs <profile> <WAY> [--full] [--tmp DIR]
                               push-romfs, with the way as an argument
  push-settings                the settings app and the Rescue app (`make`)
Of a profile with several updates the chosen one goes; the other updates'
folders on the card get the ending .off, and lose it when they are chosen.

Settings on the card:
  set <profile> <key>=<value> ...
                               changes settings.ini; option.<name>=on|off for an
                               option of the profile
  draw-dump <profile> <M> <N>  dumps the draws of N frames after M presents, at
                               the game's next start; or, instead of M:
                                 kept               the first draw into a texture
                                                    that was finished before
                                 shader <key>       the first draw with a shader
                                 size <W>x<H>       the first write to a texture
                                                    of that size
                                 sticks             both sticks pressed in
                               each of them also with `after <M>` at the end

From the card:
  ls [folder]                  names in a folder
  pull-logs [dir] [--game <profile>]
                               logs of all games (or one) and the console's
                               crash reports, to private/logs/<time>
  send-logs <dir>              such a folder to your own log server
  pull-settings <profile> <dir>
                               settings.ini and game.ini
  pull-modules <profile> [dir] modules the game loaded (NRO), to the dump, where
                               the shader extractor looks for them
  pull-album [dir] [--last N]  new screenshots and videos, to private/album
  write-ini <profile> <file>   game.ini to a file here; needs no console

Deleting:
  rm <file>                    one file of PKP2NX's folder
  rm-game <profile> <part> ... [--dry-run] [--yes]
                               parts of a game: romfs code pack fix movies logs
                               settings title, or all. Only lists them without
                               --yes (docs/usage.md)

The code: o2n_card.py (the card), sdftp_*.py (one job each).
"""
import ftplib
import functools
import os
import posixpath
import sys
import time

SCRIPTS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, SCRIPTS)
import card_ftp  # noqa: E402
import o2n_card  # noqa: E402
import o2n_profile  # noqa: E402 (tools/engine takes it from here)
import sdftp_edit  # noqa: E402
import sdftp_fetch  # noqa: E402
import sdftp_game  # noqa: E402
import sdftp_ini  # noqa: E402
import sdftp_remove  # noqa: E402
import sdftp_romfs  # noqa: E402
from sdftp_checks import Lines, options_and_patches  # noqa: E402
from sdftp_common import (DRAWDUMP_NAME, GSFOLD_NAME, MODULE_DIR, MOVIES_NAME,  # noqa: E402,F401
                          PACK_FIX_NAME, RECEIPT_SUFFIX, SBUF_NAME, die, game_folder, local_path,
                          read_profile, take_flag, take_value)
from sdftp_game import (MODULES, card_sub, missing_swaps, pack_parts, park_updates,  # noqa: E402,F401
                        receipt_there, retire_old_settings)
from sdftp_ini import ini_text  # noqa: E402
from sdftp_fetch import pull_modules  # noqa: E402
from sdftp_remove import PARTS as RM_PARTS, remove_game, rm_targets  # noqa: E402

# What other programs set or read on this module.
REPO = os.path.dirname(SCRIPTS)  # build/, games/, private/
ROOT = o2n_card.ROOT       # PKP2NX's folder on the open card
TMPDIR = None              # --tmp
ROMFS_SPLIT = 4 << 30      # a file from this size on goes in parts, since FAT32 ends there,
ROMFS_PART = 0xFFFF0000    # of this size (include/o2n/romfs.h)


def _root_changed(root):
    global ROOT
    ROOT = root


o2n_card.ROOT_USERS.append(_root_changed)

COMMANDS = {}


def command(name, usage="", count=None, flags=()):
    """Makes a function a command: COMMANDS[name](card, words). It gets the
    words as arguments and the flags (--full as full=True). A wrong count of
    words, unless count is None, stops with the usage."""
    def wrap(run):
        @functools.wraps(run)
        def started(card, words):
            given = {}
            for flag in flags:
                words, given[flag.strip("-").replace("-", "_")] = take_flag(words, flag)
            if count is not None and len(words) not in count:
                die("usage: %s %s" % (name, usage))
            return run(card, *words, **given)
        COMMANDS[name] = started
        return started
    return wrap


def of_profile(name, *needed, more="", count=(1,), flags=()):
    """The same for a command whose first word is a profile: after it comes
    what read_profile says of it. `needed` are the paths that local.ini has to
    give. Both are looked at before the card changes. `more`: the usage behind
    <profile>."""
    def wrap(run):
        @command(name, ("<profile> " + more).strip(), count, flags)
        @functools.wraps(run)
        def checked(card, profile, *words, **given):
            prof = read_profile(profile)
            for key in needed:
                local_path(prof, key)
            run(card, profile, prof, *words, **given)
        return checked
    return wrap


# --- what other programs call, with this module's folders and sizes filled in --------

def aoc_units_for(exefs, folder):
    """The add-on content beside a dump (sdftp_romfs.addons)."""
    return sdftp_romfs.addons(exefs, "%s/games/%s" % (ROOT, folder), cut())


def push_base_romfs(card, prof, full, pack=False):
    """The game data without the add-on content."""
    dest = "%s/%s/romfs" % (game_folder(card, prof), card_sub(card, prof))
    sdftp_romfs.push_base(card, prof, dest, full, pack, cut(), REPO)


def built_title(profile):
    return sdftp_game.built_title(REPO, profile)


def push_settings_app(card):
    return sdftp_game.push_settings_app(card, REPO)


def send_logs(folder, version="unknown"):
    return sdftp_fetch.send_logs(folder, version, REPO)


def cut():
    return sdftp_romfs.Cut(ROMFS_SPLIT, ROMFS_PART)


# --- a game to the card ------------------------------------------------------------------

def push_aoc(card, prof, full):
    found = aoc_units_for(local_path(prof, "exefs"), prof["folder"])
    return sdftp_romfs.push_addons(card, found, full)


def push_ini(card, profile, prof):
    path, choices = (game_folder(card, prof) + name for name in ("/game.ini", "/settings.ini"))
    new, settings = ini_text(profile)[1], card.read(card.whole(choices))
    kept = sdftp_edit.kept_defaults(card.read(card.whole(path)), new, settings)
    if kept:  # first: after a cut in between, the next copy finds nothing left to keep
        card.put_bytes(sdftp_edit.edited(settings, kept), choices)
    card.put_bytes(new, path)


def push_code(card, profile, prof):
    park_updates(card, profile, prof)
    sdftp_game.push_exefs(card, local_path(prof, "exefs"), prof["folder"], card_sub(card, prof))


@of_profile("push-game", flags=("--remade", "--other-game"))
def cmd_push_game(card, profile, prof, remade=False, other_game=False):
    # Title, pack and dump are looked at before anything goes.
    title = built_title(profile)
    sdftp_game.check_swap_targets(profile)
    sdftp_game.check_dump(profile, prof)
    push_code(card, profile, prof)
    push_ini(card, profile, prof)
    push_pack = functools.partial(sdftp_game.push_pack, remade=remade, other_game=other_game)
    for key, push in ("shader_pack", push_pack), ("movie_pack", sdftp_game.push_movies):
        pack = prof.get(key)
        if pack and os.path.isfile(os.path.expanduser(pack)):
            push(card, prof)
        elif pack:
            print("sdftp: %s is not on this PC; the console keeps its copy" % pack)
    sdftp_game.push_title(card, title)
    push_settings_app(card)


@of_profile("push-code")
def cmd_push_code(card, profile, prof):
    sdftp_game.check_swap_targets(profile)
    sdftp_game.check_dump(profile, prof)
    push_code(card, profile, prof)


@of_profile("push-ini")
def cmd_push_ini(card, profile, prof):
    sdftp_game.check_swap_targets(profile)
    push_ini(card, profile, prof)


@command("push-nsp", "<profile>", (1,))
def cmd_push_nsp(card, profile):
    sdftp_game.push_title(card, built_title(profile))


@of_profile("push-pack", "shader_pack", flags=("--remade", "--other-game"))
def cmd_push_pack(card, profile, prof, remade=False, other_game=False):
    sdftp_game.check_swap_targets(profile)
    sdftp_game.push_pack(card, prof, remade, other_game)


@of_profile("push-fix", "shader_pack")
def cmd_push_fix(card, profile, prof):
    sdftp_game.check_swap_targets(profile)
    sdftp_game.push_fix(card, prof, required=True)


@of_profile("push-sbuf", "shader_pack")
def cmd_push_sbuf(card, _profile, prof):
    sdftp_game.push_sbuf(card, prof, required=True)


@of_profile("push-gsfold")
def cmd_push_gsfold(card, _profile, prof):
    sdftp_game.push_gsfold(card, prof, required=True)


@of_profile("push-movies", "movie_pack")
def cmd_push_movies(card, _profile, prof):
    sdftp_game.push_movies(card, prof)


@of_profile("push-romfs", more="[--full] [--pack]", flags=("--full", "--pack"))
def cmd_push_romfs(card, profile, prof, full, pack):
    sdftp_game.check_dump(profile, prof)
    park_updates(card, profile, prof)
    push_base_romfs(card, prof, full, pack)
    push_aoc(card, prof, full)


@of_profile("push-aoc", more="[--full]", flags=("--full",))
def cmd_push_aoc(card, profile, prof, full):
    sdftp_game.check_dump(profile, prof)
    if not push_aoc(card, prof, full):
        print("no add-on content (aoc/<id>/romfs) of this game beside the dump", flush=True)


@command("stage-romfs")
def cmd_stage_romfs(_card, *words):
    words, tmpdir = take_value(list(words), "--tmp")
    check_tmp(tmpdir)
    words, full = take_flag(words, "--full")
    if len(words) != 2:
        die("usage: stage-romfs <profile> <WAY> [--full] [--tmp DIR] (WAY: the folder the card is "
            "mounted at, usb, or a URI such as mtp://...)")
    profile, way = words
    sdftp_game.check_dump(profile, read_profile(profile))
    on_card(way, tmpdir or TMPDIR, cmd_push_romfs, [profile] + ["--full"] * full)


@command("push-exefs", "<exefs dir> <game name> [update version]", range(2, 100))
def cmd_push_exefs(card, exefs, game, update=0, *_more):
    sdftp_game.push_exefs(card, exefs, game, sdftp_game.version_sub(int(update)))


@command("push-settings")
def cmd_push_settings(card, *_words):
    if not push_settings_app(card):
        die("%s not found; run 'make'" % os.path.join(REPO, "build", "PKP2NX.nro"))


# --- settings on the card ----------------------------------------------------------------

@command("set")
def cmd_set(card, *words):
    if len(words) < 2 or not all("=" in w for w in words[1:]):
        die("usage: set <profile> <key>=<value> ... (an option of the profile is written "
            "option.<name>=on or option.<name>=off)")
    path = game_folder(card, read_profile(words[0])) + "/settings.ini"
    options, _ = options_and_patches(Lines(words[0]))
    edits = sdftp_edit.edits_from(words[1:], options)
    card.put_bytes(sdftp_edit.edited(card.read(card.whole(path)), edits), path)


@command("set-mod")
def cmd_set_mod(card, *words):
    if len(words) != 2 or words[1] not in sdftp_edit.MODS_LINES:
        die("usage: set-mod <profile> <%s>" % "|".join(sdftp_edit.MODS_LINES))
    path = game_folder(card, read_profile(words[0])) + "/mods.ini"
    edits = sdftp_edit.mods_edits(words[1])
    card.put_bytes(sdftp_edit.edited(card.read(card.whole(path)), edits), path)


@command("draw-dump")
def cmd_draw_dump(card, *words):
    text = sdftp_edit.draw_dump_text(words[1:])
    if not text:
        die("usage: draw-dump <profile> <M> <N>\n"
            "       draw-dump <profile> kept|sticks <N> [after <M>]\n"
            "       draw-dump <profile> shader <key>|size <W>x<H> <N> [after <M>]")
    path = "%s/%s" % (game_folder(card, read_profile(words[0])), DRAWDUMP_NAME)
    card.put_bytes(text.encode(), path)
    print("  the game reads %s at its next start (a title of an old release reads %s/%s: then "
          "build the title again)" % (path, card.home, DRAWDUMP_NAME))


# --- from the card -------------------------------------------------------------------------

@command("ls")
def cmd_ls(card, *words):
    folder = words[0] if words else card.home
    for name in card.list(folder):
        print(posixpath.join(folder, name))


@command("pull-logs")
def cmd_pull_logs(card, *words):
    words, game = take_value(list(words), "--game")
    dest = words[0] if words else os.path.join(REPO, "private", "logs",
                                               time.strftime("%Y%m%d-%H%M%S"))
    sdftp_fetch.pull_logs(card, dest, game, REPO)


@command("send-logs")
def cmd_send_logs(_card, *words):
    if len(words) != 1:
        die("send-logs needs one fetched folder")
    try:
        print(send_logs(words[0]))
    except (OSError, ValueError) as e:
        die(str(e))


@of_profile("pull-settings", more="<dir>", count=(2,))
def cmd_pull_settings(card, _profile, prof, dest):
    folder = game_folder(card, prof)
    os.makedirs(dest, exist_ok=True)
    for name in "settings.ini", "game.ini":
        path, local = card.whole("%s/%s" % (folder, name)), os.path.join(dest, name)
        if card.size(path) is None:
            print("  %s is not on the card" % path)
        else:
            card.get(path, local)
            sdftp_fetch.say_file(local)


@of_profile("pull-modules", more="[dir]", count=(1, 2))
def cmd_pull_modules(card, profile, prof, dest=None):
    if not pull_modules(card, profile, dest):
        which = "update %d" % prof["version"] if prof["version"] else "the base game"
        die("no modules of %s in %s/%s yet: start the game with it on the console, then run this "
            "again" % (which, game_folder(card, prof), MODULE_DIR))


@command("pull-album")
def cmd_pull_album(card, *words):
    words, last = list(words), None
    if "--last" in words:
        i = words.index("--last")
        if not words[i + 1:] or not words[i + 1].isdigit():
            die("usage: pull-album [dir] [--last N]")
        last = int(words[i + 1])
        del words[i:i + 2]
    sdftp_fetch.pull_album(card, words[0] if words else os.path.join(REPO, "private", "album"),
                           last)


@command("write-ini", "<profile> <file>", (2,))
def cmd_write_ini(_card, profile, path):
    _, text = ini_text(profile)
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "wb") as f:
        f.write(text)
    print("  wrote    %s (%d bytes)" % (path, len(text)))


# --- deleting --------------------------------------------------------------------------------

@command("rm", "<remote file>", (1,))
def cmd_rm(card, path):
    path = card.owned(path)
    if path == card.home:
        die("refusing to remove %s itself" % path)
    if path in (card.home + "/PKP2NX.nro", card.home + "/card-id"):
        die("refusing to remove %s: PKP2NX cannot do without it" % path)
    there = card.size(path) is not None
    if there:
        card.remove(path)
    print("  %-8s %s" % ("removed" if there else "absent", path))


@command("rm-game", flags=("--dry-run", "--yes"))
def cmd_rm_game(card, *words, dry_run, yes):
    if len(words) < 2:
        die("usage: rm-game <profile> <part> [<part> ...] [--dry-run] [--yes]\n"
            "Parts: all, " + ", ".join(RM_PARTS))
    prof = read_profile(words[0])
    parts = sdftp_remove.parts_from(words[1:])
    really = yes and not dry_run
    if not (yes or dry_run):
        print("  (only a list; with --yes it is deleted)")
    found = remove_game(card, prof["folder"], o2n_profile.title_name(prof["name"], prof["folder"]),
                        parts, dry=not really)
    line = "  removed  %s  (%s)" if really else "  would remove %s  (%s)"
    for part, path in found:
        print(line % (path, sdftp_remove.TITLES[part]))
    if not found:
        print("  nothing of %s on the card" % ", ".join(map(sdftp_remove.TITLES.get, parts)))
    elif really and parts == ["all"]:
        print("  " + sdftp_remove.TITLE_NOTE)


# --- the command line -------------------------------------------------------------------------

NO_CARD = ("send-logs", "write-ini", "stage-romfs")  # stage-romfs opens the card it is given


def on_card(way, tmpdir, run, words):
    """Runs a command on the card, and closes the card whatever happens."""
    try:
        card = o2n_card.open_card(way, tmpdir, repo=REPO)
        try:
            run(card, words)
        finally:
            card.close()
    except (o2n_card.CardError, OSError) as e:
        die(str(e))
    except (ftplib.Error, EOFError) as e:
        die(card_ftp.in_words(e))


def check_tmp(folder):
    """What --tmp gave has to be there. None: it was not given."""
    if folder is not None and not os.path.isdir(folder):
        die("--tmp: there is no folder %s" % folder)


def main():
    global TMPDIR
    words, way = take_value(sys.argv[1:], "--via")
    words, TMPDIR = take_value(words, "--tmp")
    check_tmp(TMPDIR)
    run = COMMANDS.get(words[0]) if words else None
    if not run:
        sys.stdout.write(__doc__)
        sys.exit(2)
    if words[0] in NO_CARD:
        run(None, words[1:])
    else:
        on_card(way or os.environ.get("O2N_VIA"), TMPDIR, run, words[1:])


if __name__ == "__main__":
    main()
