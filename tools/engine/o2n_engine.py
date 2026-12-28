#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The engine behind the desktop app (src/gui) and any other front end: the
steps that make a game's title and copy it, run through the same code as the
command-line scripts, with every answer as one JSON object per line on stdout.

usage: o2n_engine.py [--repo DIR] [--via WAY] COMMAND [ARGUMENT ...]

--repo DIR  games/ and build/ of another checkout (tests); the scripts stay
            this checkout's
--via WAY   sdftp's way to the card: ftp (default, or O2N_VIA), usb, or the
            folder of a mounted card

The console's address and the keyset come from the environment, as for the
scripts (O2N_FTP_HOST, O2N_KEYS, ...).

This computer:
  hello                       nothing but the line that every command begins with
  doctor                      what each step needs and how to get it
  games                       the profiles in games/
  state <folder>              what is done for a game and what is next
  set-local <folder> key=value ...
                              games/<folder>/local.ini; "" removes a key
  dump-root <folder> <path>   choose the dump from its dump folder
  nup-info <file.nup>         what a NUP holds
  nup <folder> <file.nup> [<parent folder>]
                              write the profile's update out of it
  adopt-local <checkout>      local.ini (and profiles) of another checkout
  build-nsp <folder>          the game's title
  build-app                   the runtime and settings app from source
  setup-python                the shader extractor's Python
  movies <folder>             make the movie pack
  movies-check <folder>       whether the pack has what it needs
  shaders <folder>            start building the shader pack. It uses O2N_WORK,
                              O2N_OUTPUT, O2N_SHADER_JOBS, O2N_SHADER_MEM_GIB,
                              O2N_SHADER_BEST_OF_TWO and O2N_SHADER_FIX_PACK
  job-watch, job-status, job-stop <folder>
  remove-local <folder> <parts> [--dry-run]
                              nsp, pack, work, movies
  saves-here <dir>            the save backups in <dir>, without the card
  save-delete-here <dir> <name>
                              delete one of these (1.15)
  lsfg-preview <dll|cache> <path>, send-logs <folder>, new-game (gone)

The card:
  card                        reachable, and the games on it
  push <folder> <what>        game, code, ini, nsp, pack, fix, movies, romfs,
                              or changed. The settings app goes along. A
                              title is followed by its receipt, install/<Name>
                              .install.ini, with which the settings app can
                              install it (1.15). The answer's "installable"
                              says so, and so does state's copy.installable:
                              false for a copy of an older app, which "changed"
                              completes without sending the title again.
  pull <folder> modules       the modules the game saved, beside its dump
  pull-logs                   logs and crash reports into private/logs/
  push-settings               build/PKP2NX.nro
  loading-screen <folder> <light|dark|ditto|off>
  mod-tabs <folder> <shown|hidden>
                              the Mods, Cheats and Testing tabs in the game
  link-play <file>            the player's own copy of ldn_mitm, its zip or
                              exefs.nsp, for the settings app to install (1.16)
  saves <dir>                 save backups on the card, and copies in <dir>
                              ("local": the name of a backup's copy there, ""
                              without one)
  save-get <dir> [<card path> ...]
                              copy these to <dir>, or all it does not have
  save-put <dir> <file.zip>   copy one to the card's saves folder
  save-delete <dir> <card path> [<name in dir>]
                              delete one from the card, and its copy (1.15)
  save-ask <dir> [no]         have the settings app make a backup when it is
                              opened next, or not after all (1.15)
  remove <folder> <parts> [--dry-run]
                              romfs code pack fix movies logs settings title,
                              or all
  lsfg-install <cache>, lsfg-status

What push sent is recorded in games/<folder>/copied.json (git-ignored).

The lines, by their "t":
  hello     protocol ("major.minor"; a front end refuses another major),
            engine, repo, commit, source, version, platform; always first
  log       level (info or warn), text
  progress  task, done, total, unit, text; long steps may add eta and left
  result    data: the command's answer
  error     code, text, fix
  end       ok; always last
Log and error texts have IP addresses, serials and title IDs replaced.

The work is in the engine_*.py modules beside this file. Their names are all
here too, and a name set here (a test standing something in) is set in each
module that has it.
"""
import gc
import os
import sys
import types

# Isolated Python (-I) does not put a script's folder on the path.
_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)

import engine_card
import engine_copied
import engine_core
import engine_doctor
import engine_dumps
import engine_link_play
import engine_lsfg
import engine_movies
import engine_nup
import engine_packs
import engine_profiles
import engine_remove
import engine_saves
import engine_shaders
import engine_state
import engine_tools
import engine_work

_PARTS = (engine_core, engine_tools, engine_profiles, engine_work, engine_copied, engine_dumps,
          engine_packs, engine_doctor, engine_movies, engine_nup, engine_shaders, engine_card,
          engine_link_play, engine_lsfg, engine_remove, engine_saves, engine_state)
for _part in _PARTS:
    globals().update((name, value) for name, value in vars(_part).items()
                     if not name.startswith("__"))


class _Entry(types.ModuleType):
    def __setattr__(self, name, value):
        for part in _PARTS:
            if name in vars(part):
                setattr(part, name, value)
        super().__setattr__(name, value)


# This module object; it need not be in sys.modules (a loader of one file).
for _module in gc.get_referrers(globals()):
    if isinstance(_module, types.ModuleType) and vars(_module) is globals():
        _module.__class__ = _Entry


def _doctor(_args):
    return {"checks": engine_doctor.doctor_checks(), "platform": engine_core.platform_name()}


# Commands called with their arguments; the ones for the card also get --via.
COMMANDS = {
    "hello": lambda _args: {},
    "doctor": _doctor,
    "games": engine_profiles.cmd_games,
    "state": engine_state.cmd_state,
    "set-local": engine_dumps.cmd_set_local,
    "build-nsp": engine_doctor.cmd_build_nsp,
    "build-app": engine_doctor.cmd_build_app,
    "movies": engine_movies.cmd_movies,
    "movies-check": engine_movies.cmd_movies_check,
    "nup-info": engine_nup.cmd_nup_info,
    "nup": engine_nup.cmd_nup,
    "dump-root": engine_dumps.cmd_dump_root,
    "new-game": engine_dumps.cmd_new_game,
    "lsfg-preview": engine_lsfg.cmd_lsfg_preview,
    "send-logs": engine_card.cmd_send_logs,
    "adopt-local": engine_dumps.cmd_adopt_local,
    "setup-python": engine_tools.cmd_setup_python,
    "shaders": engine_shaders.cmd_shaders,
    "job-run": engine_shaders.cmd_job_run,
    "job-status": engine_shaders.cmd_job_status,
    "job-watch": engine_shaders.cmd_job_watch,
    "job-stop": engine_shaders.cmd_job_stop,
    "remove-local": engine_remove.cmd_remove_local,
    "saves-here": engine_saves.cmd_saves_here,
    "save-delete-here": engine_saves.cmd_save_delete_here,
}
CARD_COMMANDS = {
    "card": engine_card.cmd_card,
    "push": engine_card.cmd_push,
    "pull": engine_card.cmd_pull,
    "pull-logs": engine_card.cmd_pull_logs,
    "push-settings": engine_card.cmd_push_settings,
    "loading-screen": engine_card.cmd_loading_screen,
    "mod-tabs": engine_card.cmd_mod_tabs,
    "link-play": engine_link_play.cmd_link_play,
    "remove": engine_remove.cmd_remove,
    "saves": engine_saves.cmd_saves,
    "save-get": engine_saves.cmd_save_get,
    "save-put": engine_saves.cmd_save_put,
    "save-delete": engine_saves.cmd_save_delete,
    "save-ask": engine_saves.cmd_save_ask,
    "lsfg-install": engine_lsfg.cmd_lsfg_install,
    "lsfg-status": engine_lsfg.cmd_lsfg_status,
}


def take(args, option):
    """(args without `option` and its value, the value or None)"""
    if option not in args:
        return args, None
    at = args.index(option)
    if at + 1 == len(args):
        raise engine_core.Failure("usage", "%s needs a value" % option)
    return args[:at] + args[at + 2:], args[at + 1]


def _enter(repo, via):
    """Makes the checkout the one worked in, and says hello."""
    if repo:
        engine_core.REPO = globals()["REPO"] = os.path.abspath(repo)
    root = engine_core.REPO
    # As after scripts/env.sh there: relative paths are the checkout's.
    os.chdir(root)
    os.environ.setdefault("O2N_ROOT", root)
    engine_core.load_env_file()
    if via:
        os.environ["O2N_VIA"] = via  # for the checks as for the copies
    engine_core.emit("hello", protocol=engine_core.PROTOCOL, engine="o2n-engine", repo=root,
                     commit=engine_core.git_commit(root),
                     source=engine_core.checkout_source(root),
                     version=engine_core.runtime_version(),
                     platform=engine_core.platform_name())


def _dispatch(argv):
    args, repo = take(list(argv), "--repo")
    args, via = take(args, "--via")
    _enter(repo, via)
    name, rest = (args[0], args[1:]) if args else (None, [])
    if name in COMMANDS:
        return COMMANDS[name](rest)
    if name in CARD_COMMANDS:
        return CARD_COMMANDS[name](rest, via)
    raise engine_core.Failure("usage",
                              "commands: " + ", ".join([*COMMANDS, *CARD_COMMANDS]))


def _answer(argv):
    """Writes hello and the command's result or error line; True for a result."""
    try:
        engine_core.emit("result", data=_dispatch(argv))
        return True
    except engine_core.Failure as e:
        code, text, fix = e.code, e.text, e.fix
    except KeyboardInterrupt:
        code, text, fix = "stopped", "stopped", ""
    except Exception as e:  # a bug: say where, and keep the protocol
        import traceback
        code = "internal"
        text = engine_core.redact("%s: %s" % (type(e).__name__, e))
        fix = engine_core.redact(traceback.format_exc(limit=4))
    engine_core.emit("error", code=code, text=text, fix=fix)
    return False


def main():
    ok = _answer(sys.argv[1:])
    engine_core.emit("end", ok=ok)
    return int(not ok)


if __name__ == "__main__":
    raise SystemExit(main())
