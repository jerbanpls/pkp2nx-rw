# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""state <folder>: what is done for a game, what comes next and what the
front end offers for it."""
import os

import engine_copied as record
import engine_core as core
import engine_doctor as doctor
import engine_dumps as dumps
import engine_movies as movie
import engine_packs as packs
import engine_profiles as profiles
import engine_remove as removal
import engine_shaders as shader_job
import engine_work as work

# What the game's page says before a copy; neither warning stops one.
_NO_SHADERS = "The game needs its shader pack: without it, it does not run."


class _Steps:
    """The steps in order; one whose tools are missing is blocked."""

    def __init__(self, checks):
        self.checks = checks
        self.rows = []

    def add(self, sid, title, done, detail, needs=()):
        blocked = [n for n in needs
                   if self.checks.get(n, {}).get("status") not in ("ok", None)]
        status = "done" if done else "blocked" if blocked else "todo"
        row = {"id": sid, "title": title, "status": status, "detail": detail,
               "needs": [self.checks[n]["title"] for n in blocked]}
        self.rows.append(row)
        return row

    def next(self):
        return next((row["id"] for row in self.rows if row["status"] != "done"), None)


def _runtime_changed(nsp, built_with, nso):
    """pack-game.py records the runtime's SHA-256 beside the title; a title
    from before that goes by the files' dates."""
    if not os.path.isfile(nso):
        return False
    if built_with is not None and "runtime" in built_with:
        return built_with["runtime"] != core.pack_game().sha256_of(nso)
    return os.path.getmtime(nso) > os.path.getmtime(nsp)


def _icon_changed(built_with, icon):
    packer = core.pack_game()
    if built_with is not None:
        if built_with.get("icon") != packer.icon_stamp(icon):
            return "The icon changed since the last build: build it again."
    elif icon:
        return "Built before the icon was recorded, so it may lack it: build it again."
    return ""


def _title_step(steps, info):
    nsp = profiles.nsp_path(info)
    built_with = core.read_json(nsp + ".json")
    if not isinstance(built_with, dict):
        built_with = None
    packer = core.pack_game()
    built = os.path.isfile(nsp)
    nso = core.repo_path("build", "pkp2nx-game.nso")
    stale = built and _runtime_changed(nsp, built_with, nso)
    icon = info["local"].get("icon", "")
    # What a build takes (pack-game.py's rule): the chosen icon, else the
    # dump's own when the home screen takes it as it is.
    used = "" if icon == profiles.NO_ICON_CHOSEN else \
        icon or packer.dump_icon(info["local"].get("exefs")) or ""
    icon_problem = _icon_changed(built_with, used) if built and not stale else ""
    done = built and not stale and not icon_problem
    if done:
        detail = nsp
    elif stale:
        detail = "The runtime changed since the last build: build it again."
    else:
        detail = icon_problem or "Not built yet."
    steps.add("nsp", "Build the game's title (NSP)", done,
              detail + profiles.icon_line(icon, info.get("dump_icon", "")),
              ("keys", "runtime", "hacbrewpack", "switch_tools"))


def _steps_of(folder, info, checks):
    steps = _Steps(checks)
    good, detail = profiles.dump_check(info)
    steps.add("dump", "Choose your dump", good, detail)
    _title_step(steps, info)
    modules_missing = False
    if info["loads_modules"]:
        have = bool(info["local"].get("exefs")) and work.have_modules(info)
        modules_missing = not have
        steps.add("modules", "Start the game once, then fetch its modules", have,
                  profiles.dump_paths(info)[2] if have else "Not fetched yet.")
    return steps, modules_missing


def _warnings(folder, info, movies):
    """What the game needs to run right and does not have. A shader pack to
    build again (other dump, new compiler) is the step's own message: the game
    still has one. A movie pack that lacks movies is told here too."""
    found = []
    pack = profiles.local_path(info, "shader_pack")
    if not (pack and os.path.isfile(pack)) and not record.on_console(folder, "pack", info):
        found.append({"id": "shaders", "text": _NO_SHADERS})
    text = None
    if record.movies_kept_on_console(info, folder):
        # Shown as done, not as a missing file: the game plays right.
        movies.update(status="complete", text=packs.ON_CONSOLE % "movie pack")
    elif movies["status"] == "missing":
        text = "The game needs its movie pack: %s to run properly." % movies["text"][:-1]
    elif movies["status"] in ("no_file", "incomplete"):
        text = movies["text"] + " The game needs its movie pack to run properly."
    if text:
        found.append({"id": "movies", "text": text})
    return found


def cmd_state(args):
    core.usage(args, 1, "usage: state <folder>")
    folder = args[0]
    info = profiles.game_info(folder)
    checks = {c["id"]: c for c in doctor.doctor_checks()}
    steps, modules_missing = _steps_of(folder, info, checks)
    job = work.read_job(folder, work.job_version(folder))
    good, detail, failed = packs.pack_state(info, folder)
    shaders = steps.add("shaders", "Build the shader pack", good, detail,
                        shader_job.BUILD_NEEDS)
    shaders["failed"] = failed
    shaders["can_shrink"] = packs.can_shrink(info)
    shaders["waits"] = ["modules"] if modules_missing else []  # shaders refuses without
    upcoming = steps.next()
    movies = movie.movies_state(info, folder)
    movies["unfinished"] = movie.movies_unfinished(folder, info)
    warnings = _warnings(folder, info, movies)
    console = checks.get("console", {})
    parts = record.copy_state(info, folder)
    copy = {"parts": parts, "bytes": record.card_bytes(parts),
            "installable": record.title_installable(folder),
            "needs": [] if console.get("status") in ("ok", None) else [console["title"]]}
    return {"game": info, "steps": steps.rows, "next": upcoming, "job": job,
            "movies": movies, "warnings": warnings,
            "work": work.job_dir(folder), "work_root": work.work_root(), "copy": copy,
            "nsp": profiles.nsp_path(info),
            "dump_choices": dumps.dump_choices(info),
            "pack_target": work.pack_target(folder, work.work_version(folder)) or
            os.path.join(work.job_dir(folder), "shaders.pack"),
            "remove": {"card": [{"id": p, "title": t} for p, t in removal.REMOVE_TITLES],
                       "local": removal.local_remove_state(folder, info)}}
