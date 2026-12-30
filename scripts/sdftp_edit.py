# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The small files a player's choices are in on the card: a game's
settings.ini, and drawdump.txt, which asks the runtime for a draw dump."""
import re

from sdftp_checks import names_of
from sdftp_common import die

# What o2n_config_load reads (src/common/config.c), besides the option lines.
SETTINGS_KEYS = """log_level svc_trace ipc_trace boot_stop retry_stop overlay video_capture
    system_language loading_screen custom_picture render upscaling dynamic dynamic_floor texture_size
    ram_compression extra_memory romfs_read_ahead gpu_pool_premap frame_gen fourth_core
    online_events cloud_host cloud_time_port clock_date docked_output fps_limit diagnostics draw_timing gpu_timing draw_dump_sticks""".split()

# What the apps set in mods.ini (mods/pokopia/pkp_settings.cpp); the rest of that file is the game's.
MODS_LINES = ("hide_mod_tabs=on", "hide_mod_tabs=off", "vanilla=on", "vanilla=off")


def mods_edits(word):
    """As edits_from, for a line of MODS_LINES."""
    key, _, value = word.partition("=")
    return [(r"\s*%s\s*=" % key, "%s = %s" % (key, value))]


def edits_from(words, options):
    """[(the start of the line to replace, the new line)] for key=value words.
    options: the option lines of the profile."""
    known, out = names_of(options), []
    for word in words:
        key, _, value = word.partition("=")
        key, value = key.strip(), value.strip()
        if key in SETTINGS_KEYS:
            out.append((r"\s*%s\s*=" % key, "%s = %s" % (key, value)))
            continue
        if not key.startswith("option."):
            die("%s: settings.ini has no such key. It has %s, and option.<name>=on|off for the "
                "options of the profile" % (word, ", ".join(SETTINGS_KEYS)))
        name = key[len("option."):]
        if name not in known or value not in ("on", "off"):
            die("%s: an option the profile declares, on or off" % word)
        # One choice of a group turns the others off, in so many lines: one of
        # them may be on by default.
        group = name.split(":")[0] + ":"
        others = [o for o in known if ":" in name and value == "on" and o != name and
                  o.startswith(group)]
        out += [(r"\s*option\s*=\s*%s\s" % re.escape(o), "option = %s %s" % (o, state))
                for o, state in [(o, "off") for o in others] + [(name, value)]]
    return out


def kept_defaults(before, after, settings):
    """The edits that keep a player's options as they are when a new game.ini
    comes with other defaults: those are for new players. before: the card's
    game.ini, None on a card that has none. settings: its settings.ini, or None.
    An option the player chose is in there and needs nothing."""
    def options(data):
        text = (data or b"").decode("utf-8", "replace")
        return dict(re.findall(r"(?m)^\s*option\s*=\s*(\S+)\s+(on|off)\b", text))

    old, chosen = options(before), options(settings)
    return [(r"\s*option\s*=\s*%s\s" % re.escape(name), "option = %s %s" % (name, old[name]))
            for name, state in options(after).items()
            if name in old and old[name] != state and name not in chosen]


def edited(data, edits):
    """The settings.ini `data` (None: there is none) after the edits. A key
    that stands more than once keeps its first place only."""
    lines = (data or b"").decode("utf-8", "replace").splitlines()
    for start, new in edits:
        out, placed = [], False
        for line in lines:
            if re.match(start, line + " "):
                if not placed:
                    out.append(new)
                placed = True
            else:
                out.append(line)
        lines = out if placed else out + [new]
        print("  " + new)
    return "".join(line + "\n" for line in lines).encode()


def draw_dump_text(words):
    """drawdump.txt for the words after `draw-dump <profile>`, or None when
    they make no sense: from a present on, or at an event, which may count
    only from a later present on ("after M")."""
    if len(words) == 2 and words[0].isdigit() and is_count(words[1]):
        return "after %s frames %s\n" % tuple(words)
    if not words or words[0] not in EVENTS:
        return None
    event, rest = words[0], words[1:]
    if EVENTS[event]:
        what = EVENTS[event](rest[0]) if rest else None
        if not what:
            return None
        event, rest = "%s %s" % (event, what), rest[1:]
    after = ""
    if len(rest) == 3 and rest[1] == "after" and is_count(rest[2]):
        after, rest = " after %d" % int(rest[2]), rest[:1]
    if len(rest) != 1 or not is_count(rest[0]):
        return None
    return "on %s frames %s%s\n" % (event, rest[0], after)


def is_count(word):
    return word.isdigit() and int(word) > 0


def shader_key(word):
    fits = re.fullmatch("[0-9a-fA-F]{16}", word) and int(word, 16)
    return word.lower() if fits else None


def texture_size(word):
    return word if re.fullmatch("[1-9][0-9]{0,4}x[1-9][0-9]{0,4}", word) else None


# What starts a dump, and what checks the word that some of them need.
EVENTS = {"kept": None, "sticks": None, "shader": shader_key, "size": texture_size}
