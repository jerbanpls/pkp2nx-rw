# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The console's SD card: reaching it (FTP, USB or a folder), what is on it,
copying to it and from it."""
import contextlib
import os
import time

import engine_copied as record
import engine_core as core
import engine_packs as packs
import engine_profiles as profiles
import engine_shaders as shaders
import engine_tools as tools
import engine_work as work

# The sdftp.py command of each push.
PUSH = {name: "cmd_push_" + name
        for name in ("game", "ini", "nsp", "fix", "movies", "romfs", "pack", "code")}
# The parts each one records as copied. The pack's record holds the fix pack
# with it, so fix alone records nothing. The game data is a push of its own.
PUSH_RECORDS = {"game": tuple(part for part in record.COPY_PARTS if part != "romfs"),
                "nsp": ("title",), "ini": ("ini",), "fix": (),
                "romfs": ("romfs",), "movies": ("movies",),
                "pack": ("pack",), "code": ("code",)}
# push changed: (part, the push that sends it), in the order sent.
_CHANGED_ORDER = (("code", "code"), ("title", "nsp"), ("ini", "ini"), ("pack", "pack"),
                  ("movies", "movies"), ("romfs", "romfs"))
PULL = ("modules",)  # what the console gives back for a game
LOADING_SCREENS = ("light", "dark", "ditto", "off")
MOD_TABS = {"shown": "off", "hidden": "on"}  # to hide_mod_tabs in mods.ini
VANILLA = {"off": "off", "on": "on"}  # to vanilla in mods.ini
_MODULES_FIX = ("Install the title on the console, start the game and let it run for a minute "
                "(without a shader pack it draws nothing), then fetch again. If it ran and none "
                "appear: turn on the log in the settings app (Troubleshooting), start the game "
                "again, then fetch the logs under \"Something Wrong?\".")


# --- reaching it ------------------------------------------------------------------------

class CardProgress:
    """o2n_card's progress as progress lines, at most four a second over all
    files (files already the same come many a second), and always the last."""

    last = 0.0  # the last line of any file

    def __init__(self, name, size, done_before, total):
        self.name, self.size, self.total = name, size, total
        self.before = done_before
        self.sent = self.skip = 0

    def __call__(self, n):
        self.sent += n
        done = self.before + self.skip + self.sent
        now = time.time()
        if done >= self.total or now - CardProgress.last >= 0.25:
            CardProgress.last = now
            core.progress("copy", done, self.total, "bytes", self.name)

    def quiet(self):
        """The console has taken nothing for a while."""
        core.progress("copy", self.before + self.skip + self.sent, self.total, "bytes",
                      "%s: %s" % (self.name, core.sdftp().o2n_card.WAITING))


def _way_help(way):
    """What helps depends on how the card is reached."""
    if way == "ftp":
        return tools.fix_for("console")
    return tools.fix_for("console_usb" if way in ("usb", "mtp") else "console_folder")


def open_card(via):
    """(sdftp, the card)"""
    sd = core.sdftp()
    sd.REPO = core.REPO  # build/ and games/ of the checkout read
    cards = sd.o2n_card
    cards.Progress = CardProgress
    via = via or os.environ.get("O2N_VIA")
    try:
        return sd, cards.open_card(via, repo=core.REPO)
    except cards.CardError as e:
        raise core.Failure("no_card", core.redact(str(e)), _way_help((via or "ftp").strip()))


def with_card(via, work_on):
    """work_on(sdftp, card), its prints logged, the card closed after."""
    sd, card = open_card(via)
    try:
        with core.scripts_output():
            return work_on(sd, card)
    except Exception as e:
        if card.lost(e):
            raise core.Failure("lost", "The connection to the console broke.",
                               "Nothing that was on it is damaged. Check that it is awake and has a "
                               "good connection, then try again: a copy goes on where it stopped.")
        code = "no_card" if card.gone() else "card_locked" if card.locked() else "card_error"
        if isinstance(e, sd.o2n_card.CardError):
            raise core.Failure(code, core.redact(str(e)))
        why = card.refusal(e)
        if why:
            raise core.Failure(code, core.redact(why), _way_help((via or "ftp").strip()))
        raise
    finally:
        with contextlib.suppress(Exception):
            card.close()


# --- what is on it -------------------------------------------------------------------------

def posixpath_base(p):
    return p.rstrip("/").split("/")[-1]


def _parts_there(sd, card, profile, here):
    """The parts of a game the card still has. here: its folder is on it."""
    folder = profile["folder"]
    title = sd.o2n_profile.title_name(profile["name"], folder)
    parts = [p for p in sd.RM_PARTS if p != "fix"] if here else ["title"]
    # A half copy's .part file and the modules the game saved are not the part.
    # Nor is a title's receipt without the title.
    have = {part for part, path in sd.rm_targets(card, folder, title, parts)
            if not path.endswith((".part", "/modules", sd.RECEIPT_SUFFIX))}
    if here:
        names = card.list("%s/games/%s" % (sd.ROOT, folder))
        if "game.ini" in names:
            have.add("ini")
        if "shaders.pack" not in names:  # what lies beside a pack is of no use alone
            have.discard("pack")
    return have


def _with_profile():
    top = profiles.games_dir()
    folders = sorted(os.listdir(top)) if os.path.isdir(top) else []
    return [f for f in folders if os.path.isfile(os.path.join(top, f, "profile.ini"))]


def reconcile_copied(sd, card, on_card, folders=None):
    """Parts removed on the console (the settings app's Remove) come off the
    record of each game, or of `folders`, when the record is this card's.
    Only reads the card. {folder: parts taken off}"""
    cid = record.read_card_id(sd, card)
    top = profiles.games_dir()
    there = _with_profile()
    dropped = {}
    for folder in there if folders is None else [f for f in folders if f in there]:
        place = os.path.join(top, folder)
        done = record.read_copied(folder) if os.path.isfile(record.copied_path(folder)) else {}
        if not (done and cid and record.read_copied_doc(folder).get("card") == cid):
            continue
        try:
            profile = sd.read_profile(place)
        except SystemExit:  # a profile sdftp refuses
            continue
        have = _parts_there(sd, card, profile, profile["folder"] in on_card)
        gone = [part for part in record.COPY_PARTS if part in done and part not in have]
        if gone:
            record.drop_copied(folder, gone)
            dropped[folder] = gone
    return dropped


def cmd_card(args, via):
    def look(sd, card):
        root = sd.ROOT  # the app's folder on the card
        there = card.exists(root)
        names = sorted(card.list(root + "/games")) if there else []
        names = [posixpath_base(name) for name in names]
        dropped = reconcile_copied(sd, card, names) if there else {}
        cid = record.read_card_id(sd, card) if there else None
        # Games whose record is another card's: nothing of them is known to be on this one.
        others = [folder for folder in _with_profile() if not record.record_is_cards(folder, cid)]
        return {"reachable": True, "locked": card.locked(), "ounce2nx": there, "root": root, "games": names,
                "dropped": dropped, "other_card": others}

    return with_card(via, look)


# --- push ----------------------------------------------------------------------------

def changed_pushes(parts):
    """The pushes that bring the card up to date."""
    status = {p["id"]: p["status"] for p in parts}
    # Each part on its own, so that one that cannot go (no dump connected, no
    # title built yet) does not hold the others back.
    todo = [push for part, push in _CHANGED_ORDER if status.get(part) in ("never", "changed", "waiting")]
    if status.get("movies") == "removed":
        todo.append("unmovies")
    return todo


def remove_movies(sd, card, d, folder):
    """No movie pack is chosen any more: off the card and off the record."""
    name = profiles.read_keys(d)[0].get("folder", folder)
    path = "%s/games/%s/%s" % (sd.ROOT, name, sd.MOVIES_NAME)
    if card.exists(path):
        card.remove(path)
    done = record.read_copied(folder)
    done.pop("movies", None)
    record.save_copied(folder, done, record.read_copied_doc(folder).get("card"))


class _Push:
    """One push command."""

    def __init__(self, folder, what):
        self.folder, self.what = folder, what
        self.place = profiles.profile_dir(folder)
        self.info = profiles.game_info(folder)
        self.before = record.read_copied(folder)
        # The title as copied before its file was removed on the card.
        self.removed_title = record.read_copied_doc(folder).get("removed_title")
        self.pack_waits = None  # why the shader pack did not go
        self.sent = []  # card paths really sent, not found the same already
        self.todo = self.changed() if what == "changed" else [what]
        if what == "game" and any(p["id"] == "movies" and p["status"] == "removed"
                                  for p in self.state()):
            self.todo.append("unmovies")

    def state(self):
        return record.copy_state(self.info, self.folder)

    def changed(self):
        return changed_pushes(self.state())

    def check_card(self, sd, card):
        """What the card itself changes about the plan."""
        changed = self.what == "changed"
        if not record.same_card(self.folder, record.card_id(sd, card)):
            core.emit("log", level="info",
                      text="Not the same SD card as for the last copy: the record starts over.")
            self.before, self.removed_title = {}, None
            again = changed
        else:  # parts removed on the console go again
            again = changed and reconcile_copied(sd, card, card.list(sd.ROOT + "/games"),
                                                 [self.folder])
        if again:
            self.todo = self.changed()
        if changed and "nsp" not in self.todo and self.receipt_missing(sd, card):
            self.todo.append("nsp")  # the title itself is found the same and not sent
        # Only now: another card needs what the card before already has.
        if changed and not self.todo and \
                any(p["id"] == "title" and p["status"] == "missing" for p in self.state()):
            raise core.Failure("no_nsp", "The title is not built yet.", "Build the title first.")
        self.check_dump()

    def check_dump(self):
        if any(name in ("game", "code", "romfs") for name in self.todo):
            profiles.refuse_wrong_dump(self.info)

    def receipt_missing(self, sd, card):
        """Whether the copied title is without its receipt: copied by an older
        app, or cut off just before it."""
        if not any(p["id"] == "title" and p["status"] == "copied" for p in self.state()):
            return False
        return not record.title_installable(self.folder) or \
            not sd.receipt_there(card, sd.built_title(self.place))

    def pack_remade(self):
        """Whether the pack is known not to be the one that was copied."""
        return any(p["id"] == "pack" and p["status"] in ("changed", "waiting") for p in self.state())

    def pack_of_other_game(self):
        """Whether the pack that was copied is known to be of another dump."""
        entry = record.read_copied(self.folder).get("pack")
        dump, now = entry.get("dump") if isinstance(entry, dict) else None, record.copied_dump(self.info)
        return None not in (dump, now) and not work.old_stamp(dump) and dump != now

    def copy(self, sd, card):
        self.check_card(sd, card)
        send = card.send

        def counted(local, start, size, part, progress):
            self.sent.append(part)
            return send(local, start, size, part, progress)

        card.send = counted
        for push in self.todo:
            if push == "unmovies":
                remove_movies(sd, card, self.place, self.folder)
                continue
            # Looked at before the copy: a file that changes while it goes (a
            # build ending) then shows as changed since the copy.
            now = record.copy_now(self.info, self.folder)
            icon = record.title_icon(self.info)
            words = [self.place]
            if push in ("game", "pack") and self.pack_remade():
                words.append("--remade")
            other_game = self.pack_of_other_game()
            if push in ("game", "pack") and other_game:
                words.append("--other-game")
            card.pack_waits = None
            getattr(sd, PUSH[push])(card, words)
            self.pack_waits = card.pack_waits or self.pack_waits
            dump = record.copied_dump(self.info)
            # The next copy asks again for a pack that waits.
            parts = [part for part in PUSH_RECORDS[push] if part != "pack" or not card.pack_waits]
            record.write_copied(self.folder, now, parts,
                                {"title": {"icon": icon, "receipt": True}, "pack": {"dump": dump},
                                 "movies": {"dump": dump}})
            if card.pack_waits and not other_game:  # that one would not do for this game
                record.pack_waits(self.folder, now["pack"])
        # The settings app goes with every copy (push game sends it itself):
        # an old one would hide the rows of a newer runtime.
        if "game" not in self.todo:
            sd.push_settings_app(card)

    def answer(self):
        # A title that was sent has to be installed again, unless it is the
        # one copied before (its file removed on the console since).
        title = any("/install/" in path for path in self.sent)
        old = self.before.get("title")
        if not isinstance(old, dict):
            old = self.removed_title if isinstance(self.removed_title, dict) else None
        same = old is not None and \
            old.get("stamp") == record.copy_now(self.info, self.folder).get("title")
        missing = [p["id"] for p in self.state() if p["status"] == "missing"]
        app = any(posixpath_base(path).startswith("PKP2NX.nro") for path in self.sent)
        return {"pushed": self.todo, "game": self.folder, "missing": missing,
                "pack_waits": self.pack_waits or "",
                "reinstall": title and not same, "settings_app": app,
                "first_title": title and old is None,
                # The settings app on the console can install the title.
                "installable": record.title_installable(self.folder),
                # The home screen goes on showing the icon it knows.
                "icon_changed": title and old is not None and
                old.get("icon") != record.title_icon(self.info)}


def _small_pack_first(folder):
    """Gives a pack of the plain form its small form before it is copied. A copy
    never fails for it: without room or tools the pack goes as it is."""
    info = profiles.game_info(folder)
    if not packs.can_shrink(info):
        return
    pack = profiles.local_path(info, "shader_pack")
    free, size = work.free_bytes(os.path.dirname(pack)), shaders.pack_bytes(pack)
    if free is not None and free < size:
        core.emit("log", level="info", text="The shader pack stays in its large form: making it "
                  "smaller takes up to %.1f GB of free space next to it." % (size / 1e9))
        return
    core.emit("log", level="info", text="Making the shader pack smaller first. This happens once.")
    try:
        shaders.cmd_shrink_pack([folder])
    except core.Failure as e:
        core.emit("log", level="info", text="The shader pack is copied in its large form: " + e.text)


def cmd_push(args, via):
    if len(args) != 2 or args[1] not in (*PUSH, "changed"):
        raise core.Failure("usage", "usage: push <folder> <%s|changed>" % "|".join(PUSH))
    if args[1] in ("game", "pack", "changed"):
        _small_pack_first(args[0])
    push = _Push(*args)
    push.check_dump()
    with_card(via, push.copy)
    return push.answer()


def cmd_push_settings(_args, via):
    nro = core.repo_path("build", "PKP2NX.nro")
    if not os.path.isfile(nro):
        raise core.Failure("no_settings_app", "The settings app is not built yet (%s)." % nro,
                           tools.fix_for("settings_app_elsewhere"))

    def send(sd, card):
        sd.cmd_push_settings(card, [])
        return {"pushed": "settings"}

    return with_card(via, send)


def cmd_loading_screen(args, via):
    if len(args) != 2 or args[1] not in LOADING_SCREENS:
        raise core.Failure("usage", "usage: loading-screen <folder> <%s>" %
                           "|".join(LOADING_SCREENS))
    folder, screen = args
    place = profiles.profile_dir(folder)

    def change(sd, card):
        sd.cmd_set(card, [place, "loading_screen=" + screen])
        return {"loading_screen": screen, "game": folder}

    return with_card(via, change)


def set_mods_line(args, via, command, start, values):
    """One of the lines of mods.ini that the apps set: `start` and what values has for the word."""
    if len(args) != 2 or args[1] not in values:
        raise core.Failure("usage", "usage: %s <folder> <%s>" % (command, "|".join(values)))
    folder, word = args
    place = profiles.profile_dir(folder)

    def change(sd, card):
        sd.cmd_set_mod(card, [place, start + values[word]])
        return {command.replace("-", "_"): word, "game": folder}

    return with_card(via, change)


def cmd_mod_tabs(args, via):
    return set_mods_line(args, via, "mod-tabs", "hide_mod_tabs=", MOD_TABS)


def cmd_vanilla(args, via):
    return set_mods_line(args, via, "vanilla", "vanilla=", VANILLA)


# --- pull ----------------------------------------------------------------------------------

def _pull_modules(sd, card, place):
    saved = "%s/games/%s/%s" % (sd.ROOT, sd.read_profile(place)["folder"], sd.MODULE_DIR)

    def none_yet(of_what):
        return core.Failure("no_modules_yet",
                            "The console has saved no modules for this %s yet." % of_what,
                            _MODULES_FIX)

    if not any(name.endswith(".nro") for name in card.list(saved)):
        raise none_yet("game")
    count = sd.pull_modules(card, place)
    if not count:  # several updates, and only another one's are there
        raise none_yet("update")
    return count


def cmd_pull(args, via):
    if len(args) != 2 or args[1] not in PULL:
        raise core.Failure("usage", "usage: pull <folder> <%s>" % "|".join(PULL))
    folder, what = args
    place = profiles.profile_dir(folder)
    info = profiles.game_info(folder)
    good, detail = profiles.dump_check(info)
    if not good:
        raise core.Failure("no_dump", detail, "Choose the dump first: the modules go next to it.")

    def fetch(sd, card):
        return {"pulled": what, "game": folder, "count": _pull_modules(sd, card, place),
                "dir": profiles.dump_paths(info)[2]}

    return with_card(via, fetch)


# --- logs -----------------------------------------------------------------------------------

def cmd_pull_logs(args, via):
    """The runtime's logs and the crash reports, into private/logs/<time> of
    the checkout. "files": the paths under "dir"."""
    dest = core.repo_path("private", "logs", time.strftime("%Y%m%d-%H%M%S"))

    def fetch(sd, card):
        sd.cmd_pull_logs(card, [dest])
        files = [os.path.relpath(os.path.join(place, name), dest)
                 for place, _dirs, names in os.walk(dest) for name in names]
        ready = all(os.path.isfile(core.repo_path("private", "logs-send", name))
                    for name in ("logs.ini", "logs-ca.der"))
        return {"dir": dest, "files": sorted(files), "send_ready": ready}

    return with_card(via, fetch)


def cmd_send_logs(args):
    core.usage(args, 1, "Choose one fetched log folder.")
    try:
        sd = core.sdftp()
        sd.REPO = core.REPO
        sent = sd.send_logs(args[0], core.runtime_version() or "unknown")
    except (OSError, ValueError) as e:
        raise core.Failure("send-logs", str(e), "Check the home server and private/logs-send.")
    return {"id": sent, "dir": args[0]}
