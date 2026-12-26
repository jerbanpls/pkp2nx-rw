# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Checks the lines of a game's profile before they go into the console's
game.ini (sdftp_ini.py writes it).

The runtime reads game.ini with the same rules and leaves out what it does not
understand. Here a wrong line stops the copy instead, with the file and line,
so that nobody looks for the reason on the console. The limits are those of
include/o2n/config.h, patch.h, peek.h and gamelog.h."""
import datetime
import os
import re

from o2n_profile import value_of
from sdftp_common import die, profile_rows

# Pieces of the formats. A site is a place in a module: main+0x1a2b30.
MODULE = r"[A-Za-z0-9]{1,15}"
HEX32 = r"0x[0-9a-fA-F]{1,8}"
SITE = MODULE + r"\+0x(?P<at>[0-9a-fA-F]{1,8})"
BRANCH = r"bl?:" + MODULE + r"\+0x[0-9a-fA-F]{0,7}[048cC]"
NOTE = r"(?: [ -~]{1,63})?"
KEY16 = r"[0-9a-fA-F]{16}"
# A register and the steps from it to an address: x0+0x18>-0x8
STEPS = r"(?:x(?:[0-9]|[12][0-9]|30)|sp)(?:[+-]0x[0-9a-fA-F]{1,8}|>){0,8}"

PATCH = re.compile(r"%s %s (?:%s|%s)%s" % (SITE, HEX32, HEX32, BRANCH, NOTE))
OPTION = re.compile(r"(?=[^ ]{1,15} )(?P<name>[A-Za-z0-9_]+(?::[A-Za-z0-9_]+)?) "
                    r"(?P<state>on|off) [ -~]{1,63}")
SCENE = re.compile(SITE + " " + HEX32 + " (?P<new>" + HEX32 + "|" + BRANCH + ") (?P<kind>fixed|dyn|"
                   r"fpsf?|floor\.lo|floor\.hi|live\.lo|live\.hi|interval|(?:handheld|docked)\.[wh]f?)"
                   r"(?:-(?P<rank>[0-9]{1,2})/(?P<ranks>[0-9]{1,2}))?" + NOTE)
CODE = re.compile(r"cave\+0x(?P<at>[0-9a-fA-F]{1,8})(?P<words>(?: (?:%s|bl?:%s\+%s)){1,16})" %
                  (HEX32, MODULE, HEX32))
WORD_THERE = re.compile("%s %s(?: .*)?" % (SITE, HEX32))
STALL_DUMP = re.compile("%s %s:0x(?P<size>[0-9a-fA-F]{1,6})" % (SITE, STEPS))
PROBE_IF = re.compile(r"%s %s(?:&0x[0-9a-fA-F]{1,16})? (?:==|!=|>=|<) 0x[0-9a-fA-F]{1,16}" %
                      (SITE, STEPS))
PROBE_VALUES = re.compile("%s %s" % (SITE, STEPS))
# The word there, a register, and at most one "maxN" right after it.
GATE = r"%s %s %s(?:[0-9]|1[0-5])(?: max[1-4](?=(?: |$)))?(?! max)(?: .*)?"
PERCENT = r"([0-9]{1,4})(?:\.([0-9]))?"
GPU_TIME = re.compile(
    "%s %s x(?:[0-9]|1[0-5])(?: over %s/([0-9]{1,3}) under %s/([0-9]{1,3}) hold %s)?"
    r"(?!(?: (?:over|under|hold)\b))(?: .*)?" % (SITE, HEX32, PERCENT, PERCENT, PERCENT))
SWAP = re.compile("(?:@(?P<option>\\S+) (?:@(?P<also>\\S+) )?)?(?P<old>%s) (?P<new>%s)(?: .*)?" % (KEY16, KEY16))
DEPTH_OFF = re.compile(r"(?:@(?P<option>\S+) )?(?P<key>%s)(?: .*)?" % KEY16)

SCENE_RANKS = 32
HIDE_BYTES = 160
NOTE_BYTES = 96


class Lines:
    """A profile read once: its lines, by key."""

    def __init__(self, path):
        self.path = path
        self.rows = profile_rows(path)

    def of(self, *keys):
        """[(where, key, value)] of the lines with these keys, in order,
        without comments and with single spaces."""
        return [(at, k, " ".join(value_of(k, v).split())) for at, k, v in self.rows if k in keys]

    def last(self, key):
        """(where, value) of the line that counts, or None."""
        found = self.of(key)
        return (found[-1][0], found[-1][2]) if found else None

    def only(self, key):
        """(where, value) of a key that may stand once, or None."""
        found = self.of(key)
        if len(found) > 1:
            die("%s: a second %s line; the runtime takes one" % (found[1][0], key))
        return (found[0][0], found[0][2]) if found else None

    def at_most(self, limit, values, what):
        """values, when the runtime has room for that many."""
        if len(values) > limit:
            die("%s has %d %s; the runtime takes at most %d" % (self.path, len(values), what, limit))
        return values


def on_word(match):
    """Whether the line has its form and its place is a whole instruction."""
    return bool(match) and int(match["at"], 16) % 4 == 0


def names_of(options):
    return [o.split(" ", 1)[0] for o in options]


def shader_keys(at, key, value, what="shader", least=0):
    """The keys of one line, 16 hex digits each, between commas or spaces."""
    keys = value.replace(",", " ").split()
    if len(keys) < least or not all(re.fullmatch(KEY16, k) for k in keys):
        die("%s: %s takes 16-digit %s keys" % (at, key, what))
    return [k.lower() for k in keys]


# --- a value from a list ------------------------------------------------------

def spoken(choices):
    """on, off or alternate"""
    return " or ".join([", ".join(choices[:-1]), choices[-1]])


def choice(lines, key, choices, wanted=None):
    """The value of a key that takes one of a few words, or None."""
    found = lines.last(key)
    if not found:
        return None
    if found[1] not in choices:
        die("%s: %s must be %s" % (found[0], key, wanted or spoken(choices)))
    return found[1]


# --- options and patches ------------------------------------------------------

def options_and_patches(lines):
    """(option lines, patch lines). An option set is `<name> on|off <label>`;
    <group>:<value> names one choice of a group. A patch may begin with
    @<option> of an option above it."""
    options, patches, group_on = [], [], set()
    for at, key, value in lines.rows:
        if key == "option":
            value = " ".join(value.split())  # a label may hold " #"
            m = OPTION.fullmatch(value)
            if not m:
                die("%s: option must be '<name> <on|off> <label>': a name of up to 15 letters, digits "
                    "and _, or two such parts with a : between them, and a label of up to 63 plain "
                    "characters" % at)
            if m["name"] in names_of(options):
                die("%s: option %s is declared twice" % (at, m["name"]))
            group, member, _ = m["name"].partition(":")
            if member and m["state"] == "on":
                if group in group_on:
                    die("%s: group %s already has a member on by default" % (at, group))
                group_on.add(group)
            options.append(value)
        elif key == "patch":
            value = " ".join(value_of(key, value).split())
            words = value
            if value.startswith("@"):
                name, _, words = value[1:].partition(" ")
                declared(at, key, name, options)
            if not on_word(PATCH.fullmatch(words)):
                die("%s: patch must be '[@<option>] <module>+0x<offset> 0x<old word> <new word> "
                    "[note]': a 4-aligned offset, a new word that is 0x<hex> or b:/bl:<module>+0x<offset>, "
                    "and a note of up to 63 plain characters" % at)
            patches.append(value)
    lines.at_most(512, patches, "patches")
    lines.at_most(48, options, "options")
    return options, patches


def declared(at, key, name, options):
    """Stops for an option that no line above has made."""
    if name not in names_of(options):
        die("%s: %s names option %s, which no option line above declares" % (at, key, name))


def option_extras(lines, options):
    """What the settings app needs for the options: (the `upscale` value or
    None, the notes, which of scene_upscale and upscale_always are on)."""
    upscale, notes, switched_on, seen = None, [], [], []
    for at, key, value in lines.of("option", "note", "upscale", "scene_upscale", "upscale_always"):
        if key == "option":
            seen += value.split()[:1]
        elif key == "note":
            name, _, text = value.partition(" ")
            declared(at, key, name, [s for s in seen if s in names_of(options)])
            if not 0 < len(text.encode()) < NOTE_BYTES:
                die("%s: note must be '<option> <text>', the text under %d bytes" %
                    (at, NOTE_BYTES))
            if name in names_of(notes):
                die("%s: option %s has a note already" % (at, name))
            notes.append(value)
        elif key == "upscale":
            words = value.split()
            fits = upscale is None and len(words) in (1, 2) and \
                any(s.startswith(words[0] + ":") for s in seen)
            if not fits or (len(words) == 2 and ":".join(words) not in seen):
                die("%s: upscale must be one line '<group> [<choice>]', below the option lines of that "
                    "group and with one of its choices" % at)
            upscale = value
        else:
            if value != "on" or key in switched_on:
                die("%s: %s must be one '%s = on' line" % (at, key, key))
            switched_on.append(key)
    return upscale, notes, switched_on


def cave_code(lines):
    """The `code` lines that scripts/o2n_cave.py makes: words for the
    cave, the 16 KiB of code the runtime adds to the game; each word once."""
    out, used, branches = [], set(), 0
    for at, _, value in lines.of("code"):
        m = CODE.fullmatch(value)
        if not on_word(m):
            die("%s: code must be 'cave+0x<offset> <word> ...', with a 4-aligned offset and 1 to 16 "
                "words, each 0x<hex> or b:/bl:<module>+0x<offset>" % at)
        words = m["words"].split()
        for place, word in enumerate(words, int(m["at"], 16) // 4):
            if place >= 0x1000 or place in used:
                die("%s: code word cave+0x%x is outside the cave or set twice" % (at, place * 4))
            used.add(place)
            branches += word[0] == "b"
        out.append(value)
    if branches > 32:
        die("%s has %d code branches; the runtime takes at most 32" % (lines.path, branches))
    return out


# --- shaders ------------------------------------------------------------------

def shader_swaps(lines, options):
    """`[@<option> [@<option>]] <key> <key> [note]`: the second shader for the
    first, while each named option is on."""
    out = []
    for at, key, value in lines.of("shader_swap"):
        m = SWAP.fullmatch(value)
        if not m or m["old"].lower() == m["new"].lower():
            die("%s: shader_swap must be '[@<option> [@<option>]] <key> <new key> [note]', with two different "
                "keys of 16 hex digits" % at)
        for name in filter(None, (m["option"], m["also"])):
            declared(at, key, name, options)
        out.append(value)
    return lines.at_most(128, out, "shader_swap lines")


def depth_off(lines, options):
    """`[@<option>] <key> [note]`: pixel shaders that lose their depth output."""
    out, seen = [], set()
    for at, key, value in lines.of("shader_depth_off"):
        m = DEPTH_OFF.fullmatch(value)
        if not m:
            die("%s: shader_depth_off must be '[@<option>] <key> [note]', with a key of 16 "
                "hex digits" % at)
        if m["option"]:
            declared(at, key, m["option"], options)
        if m["key"].lower() in seen:
            die("%s: shader_depth_off names %s a second time" % (at, m["key"]))
        seen.add(m["key"].lower())
        out.append(value)
    return lines.at_most(64, out, "shader_depth_off lines")


def left_out(lines, key, limit):
    """The keys of all gpu_bisect or gpu_skip lines."""
    keys = [k for at, _, value in lines.of(key) for k in shader_keys(at, key, value)]
    if len(keys) > limit:
        die("%s: %s lists %d keys (%d at most)" % (lines.path, key, len(keys), limit))
    return keys


def bisect_phase(lines):
    """gpu_bisect_ms, a number, or None."""
    found = lines.last("gpu_bisect_ms")
    if found and not (found[1].isdigit() and 100 <= int(found[1]) <= 60000):
        die("%s: gpu_bisect_ms must be 100-60000" % found[0])
    return int(found[1]) if found else None


# --- the size of the scene -----------------------------------------------------

def scene_word_fits(kind, new):
    """Whether the runtime can put this kind of value into the new word `new`:
    a movz or movk with the right shift, or a data word of 0."""
    if new.startswith("b"):
        return kind in ("fixed", "dyn")
    word = int(new, 16)
    if kind in ("fixed", "dyn"):
        return True
    if kind.startswith("live."):
        return word == 0
    move, shift = word & 0x7F800000, word >> 21 & 3
    movz, movk = move == 0x52800000, move == 0x72800000
    if kind.startswith("floor."):
        return (movz or movk) and shift == (kind == "floor.hi")
    if word == 0:
        return True
    as_float = kind.endswith("f")
    if movz:
        return shift == as_float
    # Only a size comes in two halves; a 32-bit movk has two shifts.
    return movk and "." in kind and not as_float and (word >> 31 == 1 or shift < 2)


def scene_ranks_fit(kind, rank, ranks):
    return rank is None or (kind.startswith(("handheld", "docked")) and
                            int(rank) <= int(ranks) and 1 <= int(ranks) <= SCENE_RANKS)


def scene_sizes(lines):
    """(size_step or None, the scene_size lines): the grid of render sizes and
    the words that the runtime makes from the player's render settings."""
    step, sites = None, []
    for at, key, value in lines.of("size", "size_step", "scene_size"):
        if key == "size":
            die("%s: the runtime no longer takes size lines. The player chooses the render size; "
                "delete the size lines of the profile and the options that "
                "belonged to them (docs/profile.md)" % at)
        elif key == "size_step":
            m = re.fullmatch("([0-9]{1,3})x([0-9]{1,3})", value)
            if step or not m or not all(1 <= int(n) <= 512 for n in m.groups()):
                die("%s: size_step must be one '<width>x<height>' line, each 1..512" % at)
            step = value
        else:
            m = SCENE.fullmatch(value)
            if not on_word(m) or not scene_ranks_fit(m["kind"], m["rank"], m["ranks"]) or \
                    not scene_word_fits(m["kind"], m["new"]):
                die("%s: scene_size must be '<module>+0x<offset> 0x<old word> <new word> "
                    "<kind>[-<rank>/<ranks>] [note]' (a 4-aligned offset; kind fixed, dyn, fps[f], "
                    "interval, handheld.w/.h[f], docked.w/.h[f], floor.lo/.hi or live.lo/.hi; "
                    "new word: any for fixed and dyn; for sizes, fps and interval 0 or the movz or "
                    "movk that takes the value; for floor.lo/hi a movz or movk with that half's "
                    "shift; "
                    "for live.lo/hi 0 (a data word); or b:/bl:<module>+0x.. on "
                    "fixed and dyn; ranks only on sizes, rank 0..ranks, ranks 1..%d)" %
                    (at, SCENE_RANKS))
            sites.append(value)
    return step, lines.at_most(128, sites, "scene_size lines")


def size_default(lines, key):
    """render or dynamic_floor: `<width>x<height>`, or None."""
    found = lines.last(key)
    if not found:
        return None
    m = re.fullmatch("([0-9]+)x([0-9]+)", found[1])
    if not m or min(map(int, m.groups())) < 16 or max(map(int, m.groups())) > 4096:
        die("%s: %s must be <width>x<height>, each 16 to 4096" % (found[0], key))
    return found[1]


def scene_fxaa(lines, options):
    found = lines.of("scene_fxaa")
    if not found:
        return None
    m = re.fullmatch(r"(?:@(\S*) )?on", found[0][2])
    if len(found) > 1 or not m:
        die("%s: scene_fxaa must be one '[@<option>] on' line" % found[-1][0])
    if m[1] is not None:
        declared(found[0][0], "scene_fxaa", m[1], options)
    return found[0][2]


def max_anisotropy(lines, options):
    """The lines for game.ini: the value for always, then each option's."""
    always, with_option = [], {}
    for at, key, value in lines.of("gpu_max_anisotropy"):
        name = None
        if value.startswith("@"):
            name, _, value = value[1:].partition(" ")
            declared(at, key, name, options)
        if value not in ("1", "2", "4", "8", "16"):
            die("%s: gpu_max_anisotropy must be '[@<option>] <n>', with n 1, 2, 4, 8 or 16" % at)
        if name:
            with_option[name] = "@%s %s" % (name, value)
        else:
            always = [value]
    return always + list(with_option.values())


# --- frames ---------------------------------------------------------------------

def frame_site(lines, key, register, wanted):
    """present_gate and frame_steps: a place in the game, the word there and
    the register with the count, or None."""
    found = lines.only(key)
    if not found:
        return None
    if not on_word(re.fullmatch(GATE % (SITE, HEX32, register), found[1])):
        die("%s: %s must be '<module>+0x<offset> 0x<word there> %s<n> [max<k>] [note]' with a "
            "4-aligned offset, %s and k 1 to 4" % (found[0], key, wanted, wanted + "0 to " +
                                                   wanted + "15"))
    return found[1]


def gate_keeps(lines, gate):
    """present_gate_keep: the compute shaders that also run for a frame that
    is not shown."""
    found = lines.of("present_gate_keep")
    keys = []
    for at, key, value in found:
        keys += shader_keys(at, key, value, "compute shader", 1)
    if len(keys) > 32:
        die("%s: present_gate_keep lists %d keys (32 at most)" % (lines.path, len(keys)))
    if keys and not gate:
        die("%s: present_gate_keep needs a present_gate line" % found[0][0])
    return keys


def scene_aim(lines):
    found = lines.only("scene_aim")
    if not found:
        return None
    if not re.fullmatch("[0-9]{2,3}", found[1]) or not 50 <= int(found[1]) <= 100:
        die("%s: scene_aim must be a percent from 50 to 100" % found[0])
    return str(int(found[1]))


def scene_gpu_time(lines):
    found = lines.only("scene_gpu_time")
    if not found:
        return None
    m = GPU_TIME.fullmatch(found[1])
    fits = on_word(m)
    if fits and m[2]:
        # Tenths of a percent, and for how many frames.
        over, under, hold = (int(m[i]) * 10 + int(m[i + 1] or 0) for i in (2, 5, 8))
        fits = 10 <= under < hold < over <= 3000 and all(1 <= int(m[i]) <= 255 for i in (4, 7))
    if not fits:
        die("%s: scene_gpu_time must be '<module>+0x<offset> 0x<word there> x<n> [over <percent>/"
            "<count> under <percent>/<count> hold <percent>] [note]' with a 4-aligned offset, "
            "n 0 to 15, percents from 1 to 300 of which under < hold < over, and "
            "counts 1 to 255" % found[0])
    return found[1]


# --- finding faults ---------------------------------------------------------------

def stall_dumps(lines):
    out = []
    for at, _, value in lines.of("stall_dump"):
        m = STALL_DUMP.fullmatch(value)
        size = int(m["size"], 16) if on_word(m) else 0
        if size % 8 or not 8 <= size <= 0x100000:
            die("%s: stall_dump must be '<module>+0x<offset> <register><steps>:0x<size>' with a "
                "4-aligned offset and a size of 0x8 to 0x100000 that 8 divides" % at)
        out.append(value)
    return lines.at_most(16, out, "stall_dump lines")


def stall_samples(lines):
    found = lines.last("stall_samples")
    if not found:
        return None
    times = [int(t) if t.isdigit() else 0 for t in found[1].split()]
    if len(times) != 2 or not 5 <= times[0] < times[1] <= 3600:
        die("%s: stall_samples must be two whole seconds, 5 <= first < second <= 3600" % found[0])
    return "%d %d" % tuple(times)


def discard_pool(lines):
    found = lines.last("nvn_discard_pool")
    if not found:
        return None
    if not found[1].isdigit() or not 1 <= int(found[1]) <= 7:
        die("%s: nvn_discard_pool must be a pool slot, 1 to 7" % found[0])
    return int(found[1])


def game_logs(lines):
    out = []
    for at, _, value in lines.of("game_log"):
        if not on_word(WORD_THERE.fullmatch(value)):
            die("%s: game_log must be '<module>+0x<offset> 0x<word there> [note]' with a "
                "4-aligned offset" % at)
        out.append(value)
    return lines.at_most(4, out, "game_log lines")


def probes(lines):
    """The probe, probe_if and probe_values lines, as three lists; the last
    two belong to a probe at the same place."""
    forms = (("probe", WORD_THERE, "'<module>+0x<offset> 0x<word there> [note]' with a "
              "4-aligned offset"),
             ("probe_if", PROBE_IF, "'<module>+0x<offset> <register><steps>[&0x<mask>] "
              "<== != >= <> 0x<value>'"),
             ("probe_values", PROBE_VALUES, "'<module>+0x<offset> <register><steps>'"))
    out = {}
    for key, form, wanted in forms:
        out[key] = []
        for at, _, value in lines.of(key):
            if not on_word(form.fullmatch(value)):
                die("%s: %s must be %s" % (at, key, wanted))
            place = value.split(" ", 1)[0]
            if key != "probe" and place not in names_of(out["probe"]):
                die("%s: %s %s has no probe line at that place" % (at, key, place))
            out[key].append(value)
    for key in out:
        lines.at_most(8, out[key], key + " lines")
    return out["probe"], out["probe_if"], out["probe_values"]


# --- the rest -------------------------------------------------------------------

def language(lines):
    found = lines.last("language")
    if found and not re.fullmatch("[A-Za-z][A-Za-z0-9-]{0,6}", found[1]):
        die("%s: language must be a language code such as en-US" % found[0])
    return found[1] if found else None


def events(lines):
    """`<first day> <last day> <label>`, as the runtime reads them."""
    out = []
    for at, _, value in lines.of("event"):
        first, last, label = (value.split(None, 2) + ["", "", ""])[:3]
        if not (is_day(first) and is_day(last) and first <= last and
                0 < len(label.encode()) < 48):
            die("%s: event must be '<YYYY-MM-DD> <YYYY-MM-DD> <label>' (first day, last day, a "
                "label of under 48 characters)" % at)
        out.append(value)
    if len(out) > 32:
        die("%s: at most 32 event lines" % lines.path)
    return out


def is_day(text):
    """A real day from 2000 to 2099, as 2026-03-10."""
    if not re.fullmatch("20[0-9]{2}-[0-9]{2}-[0-9]{2}", text):
        return False
    try:
        return bool(datetime.date.fromisoformat(text))
    except ValueError:
        return False


def hidden_files(lines, romfs):
    """romfs_hide: files of the dump's romfs folder that the game is not to
    see. romfs(): that folder, asked for only when there is such a line."""
    out = []
    for at, key, value in lines.rows:
        if key != "romfs_hide":
            continue
        value = value_of(key, value)  # spaces inside a name count
        if len(value.encode()) >= HIDE_BYTES or {"", ".", ".."} & set(value.split("/")):
            die("%s: romfs_hide must be the path of a file or folder inside romfs "
                "(no leading or trailing '/', no '.' or '..'), under %d bytes" % (at, HIDE_BYTES))
        if not os.path.exists(os.path.join(romfs(), value)):
            die("%s: romfs_hide %s is not in %s" % (at, value, romfs()))
        out.append(value)
    return lines.at_most(16, out, "romfs_hide lines")
