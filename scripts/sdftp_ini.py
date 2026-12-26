# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""Writes the console's game.ini from a game's profile.

The text is a format: the desktop app compares it with what it sent last to
know whether a copy is due. Changing a comment line, or the order, asks every
player to copy again."""
import o2n_profile
import sdftp_checks as checks
from sdftp_common import beside_exefs, die, read_profile

HEAD = """\
# Written by scripts/sdftp.py push-game. The installed title with this
# title_id boots this folder.
name = %s
title_id = 0x%016x
"""

MEMORY_KEYS = """memory lazy_heap_mib lazy_chunk_kib lazy_alias zram_pools zram_hot_backoff
    gpu_map_headroom_mib ram_compression reclaim_urgent_below_mib memory_wait_wake gpu_map_quick
    shader_prefetch_mib""".split()

# Keys for the title's build and for this computer: not for the console.
NOT_FOR_THE_CONSOLE = {*o2n_profile.TITLE_KEYS, *o2n_profile.LOCAL_KEYS}

SWITCH = ("off", "on", "alternate")
DOCS = "(docs/profile.md)."

# Keys that take one word of a few: what the comment above the line says
# (in lines), the words, the key. Two groups, since other keys stand between.
CHOICES = (
    ("gpu_barrier_l2", ("on", "off", "alternate"),
     "Whether game barriers flush the GPU's L2 cache " + DOCS),
    ("gpu_bind_cache", SWITCH,
     "Whether draws send only the bindings that changed " + DOCS),
    ("gpu_gs_fold", SWITCH,
     "Whether draws through pass-through geometry shaders go once per viewport "
     "with no geometry stage " + DOCS),
    ("lock_spin", SWITCH,
     "Whether the call gate checks a game lock for a few microseconds before\n"
     "the kernel's wait for it " + DOCS),
    ("nvn_command_ask", ("driver", "remember", "spill", "alternate"),
     "What the runtime asks the game's command memory callback for\n" + DOCS),
    ("nvn_command_min", ("512", "1024", "2048", "4096", "8192", "16384"),
     "The least command memory the device reports and the runtime asks\n"
     "the game's callback for " + DOCS),
    ("present_pacing", ("off", "on"),
     "Whether the presenting thread sleeps after each present so the next\n"
     "frame begins later " + DOCS),
    ("gpu_clear_skip", ("on", "off", "alternate"),
     "Whether a clear that repeats the last one is left out " + DOCS),
    ("gpu_render_condition", ("on", "off", "alternate"),
     "Whether the game's conditional rendering (its occlusion tests) reaches\n"
     "the GPU " + DOCS),
    ("gpu_sync_ahead", SWITCH,
     "Whether sync waits of frames that are not shown are answered before\n"
     "the GPU is done " + DOCS),
    ("gpu_frame_ahead", SWITCH,
     "Whether the game's frame fence wait is answered once the GPU has its\n"
     "frame and passed the one before " + DOCS),
    ("gpu_tiled_cache", SWITCH,
     "Whether the game's tiled cache actions reach the GPU " + DOCS),
    ("gpu_cached_pools", ("uncached", "cached"),
     "How the game's CPU-cached memory pools are mapped for the CPU " + DOCS),
    ("gpu_uncached_pools", ("uncached", "cached"),
     "How the GPU maps the game's GPU-uncached memory pools " + DOCS),
    ("gpu_timestamps", ("ns", "raw"),
     "The unit of GPU counter report timestamps " + DOCS),
    ("gpu_ordered_dither", ("keep", "flat"),
     "Whether ordered-dither tables in shader constants stay " + DOCS),
    ("texture_size", ("full", "2048", "1024", "512", "256", "128"),
     "The Texture size setting's default " + DOCS))
FAULT_FINDING = (
    ("frame_gen_turns", "off hold patient alternate"),
    ("picture_timing", "off on"),
    ("gpu_serialize", "off lists calls queues kick own"),
    ("gpu_async_submit", "on off"),
    ("gpu_l2_wait", "off barriers lists"),
    ("gpu_list_split", "on off"),
    ("gpu_kick_split", "on off"),
    ("gpu_dry_fence", "on off"),
    ("gpu_replay_rare", "on off"),
    ("gpu_zcull", "all main off"),
    ("gpu_target_barrier", "on off alternate"),
    ("gpu_swapchain_images", "game 2 3 4"),
    ("gpu_readback", "off on"),
    ("gpu_passthrough_test", "off on"),
    ("zalias_probe", "off on"),
    ("gpu_present_wait", "service game"))


class GameIni:
    """The text as it grows, and what the run says about it."""

    def __init__(self, head):
        self.text = head

    def note(self, comment):
        self.text += "".join("# %s\n" % line for line in comment.split("\n"))

    def add(self, key, *values):
        self.text += "".join("%s = %s\n" % (key, v) for v in values)

    def section(self, comment, key, values, say=None):
        """One line for each value under a comment; nothing without a value."""
        if values:
            self.note(comment)
            self.add(key, *values)
            if say:
                tell(say)

    def single(self, comment, key, value):
        """A key with one value, unless that is None or empty."""
        self.section(comment, key, [value] if value else [], "%s = %s" % (key, value))

    def keys(self):
        return {line.split("=", 1)[0].strip() for line in self.text.splitlines()
                if "=" in line and line[0] != "#"}


def tell(what):
    print("game.ini: " + what)


def ini_text(profile):
    """(the game's folder, the bytes of its game.ini)."""
    prof = read_profile(profile)
    lines = checks.Lines(profile)
    options, patches = checks.options_and_patches(lines)
    hidden = checks.hidden_files(lines, lambda: beside_exefs(prof, "romfs"))
    ini = GameIni(HEAD % (prof["name"], prof["title_id"]))

    add_memory(ini, prof)
    if options:
        add_options(ini, lines, options)
    add_words(ini, lines, options, patches)
    ini.section("RomFS paths the runtime leaves out (include/o2n/config.h).", "romfs_hide", hidden,
                "romfs_hide " + ", ".join(hidden))
    add_clocks(ini, prof)
    ini.single("The language the game is told to use " + DOCS, "language", checks.language(lines))
    add_probes(ini, lines)
    add_frames(ini, lines)
    ini.single("When the stall report samples a presenting game " + DOCS,
               "stall_samples", checks.stall_samples(lines))
    ini.single("A diagnostic: this NVN pool discards textures that are not render targets.",
               "nvn_discard_pool", checks.discard_pool(lines))
    for key, words, comment in CHOICES:
        ini.single(comment, key, checks.choice(lines, key, words))
    add_picture(ini, lines, options)
    add_fault_finding(ini, lines)
    add_play(ini, prof, lines)
    dumps = checks.stall_dumps(lines)
    ini.section("Memory the stall report shows (include/o2n/peek.h).", "stall_dump", dumps,
                "%d stall_dump line(s)" % len(dumps))

    nothing_lost(lines, ini)
    return prof["folder"], ini.text.encode()


def add_memory(ini, prof):
    given = [(key, prof[key]) for key in MEMORY_KEYS if prof.get(key)]
    if given:
        ini.note("Memory settings from the profile " + DOCS)
        for key, value in given:
            ini.add(key, value)
        tell(", ".join("%s = %s" % pair for pair in given))


def add_options(ini, lines, options):
    ini.section("Option sets from the profile (include/o2n/config.h); the settings app\n"
                "turns them on or off.", "option", options)
    tell("option(s) " + ", ".join("%s (%s)" % tuple(o.split()[:2]) for o in options))
    upscale, notes, switched_on = checks.option_extras(lines, options)
    ini.section("The option group that picks how the game upscales its scene.", "upscale",
                [upscale] if upscale else [])
    for key, comment in (
            ("scene_upscale", "The runtime's upscalers replace the game's stretch of its scene."),
            ("upscale_always", "The game upscales its scene at every render size; the picture is\n"
                               "the render size.")):
        ini.single(comment, key, "on" if key in switched_on else None)
    ini.section("What the settings app says under a row for these choices.", "note", notes,
                "%d note(s)%s" % (len(notes), ", upscale = " + upscale if upscale else ""))


def add_words(ini, lines, options, patches):
    """What changes in the game's code: patches, the cave, shaders, sizes."""
    ini.section("Word patches from the profile (include/o2n/patch.h).", "patch", patches,
                "%d patch(es)" % len(patches))
    code = checks.cave_code(lines)
    ini.section("Code for the cave, assembled by scripts/o2n_cave.py (include/o2n/patch.h).",
                "code", code, "%d code line(s)" % len(code))
    swaps = checks.shader_swaps(lines, options)
    ini.section("Shaders loaded as replacements from the pack while their option is on\n"
                "(include/o2n/config.h).", "shader_swap", swaps,
                "%d shader_swap line(s)" % len(swaps))
    flat = checks.depth_off(lines, options)
    ini.section("Pixel shaders loaded without their depth output while their option is on\n"
                "(include/o2n/config.h).", "shader_depth_off", flat,
                "%d shader_depth_off line(s)" % len(flat))
    step, sites = checks.scene_sizes(lines)
    if step or sites:
        ini.note("The render size grid and the words built from the render settings\n"
                 "(include/o2n/config.h).")
        ini.add("size_step", *[step] if step else [])
        ini.add("scene_size", *sites)
        tell("size_step %s, %d scene_size line(s)" % (step, len(sites)))


def add_clocks(ini, prof):
    # The first choice is what a game.ini without the line means.
    clocks = prof.get("handheld_clocks")
    if clocks and clocks != o2n_profile.CLOCKS[0]:
        ini.single("The clocks the runtime asks for in handheld mode, from local.ini\n" + DOCS,
                   "handheld_clocks", clocks)


def add_probes(ini, lines):
    logs = checks.game_logs(lines)
    ini.section("The game's debug print, sent to the log (include/o2n/gamelog.h).", "game_log",
                logs, "%d game_log line(s)" % len(logs))
    probes, tests, values = checks.probes(lines)
    if probes:
        ini.section("Probes and their tests (include/o2n/gamelog.h).", "probe", probes)
        ini.add("probe_if", *tests)
        ini.add("probe_values", *values)
        tell("%d probe line(s), %d probe_if line(s), %d probe_values line(s)" %
             (len(probes), len(tests), len(values)))


def add_frames(ini, lines):
    """Which frames are shown, and what the game is told about their time."""
    def site(comment, key, value, what):
        ini.section(comment, key, [value] if value else [],
                    value and "%s at %s" % (what, value.split()[0]))

    gate = checks.frame_site(lines, "present_gate", "[wx]", "w")
    site("The present gate (include/o2n/pgate.h): the runtime picks the frames shown.",
         "present_gate", gate, "present gate")
    keep = checks.gate_keeps(lines, gate)
    ini.section("The compute shaders frames not shown run (include/o2n/config.h).",
                "present_gate_keep", [" ".join(keep)] if keep else [],
                "frames not shown run %d compute shader(s)" % len(keep))
    ini.single("The share of a frame the game's resolution controller aims for " + DOCS,
               "scene_aim", checks.scene_aim(lines))
    site("Frame steps (include/o2n/pgate.h): the runtime gives each such frame its steps of the "
         "game.", "frame_steps", checks.frame_site(lines, "frame_steps", "x", "x"), "frame steps")
    site("The game's resolution controller gets the runtime's GPU time (include/o2n/gfx.h).",
         "scene_gpu_time", checks.scene_gpu_time(lines), "scene GPU time")


def add_picture(ini, lines, options):
    for key, setting in ("render", "Render resolution"), ("dynamic_floor", "Lowest resolution"):
        ini.single("The %s setting's default %s" % (setting, DOCS), key,
                   checks.size_default(lines, key))
    ini.single("The Dynamic resolution setting's default " + DOCS, "dynamic",
               checks.choice(lines, "dynamic", ("on", "off")))
    aniso = checks.max_anisotropy(lines, options)
    ini.section("The most anisotropic filtering a sampler gets, some lines only while\n"
                "their option is on " + DOCS, "gpu_max_anisotropy", aniso,
                "gpu_max_anisotropy = " + ", ".join(aniso))
    ini.single("The priority a game thread gets back after a wait for the graphics service.",
               "caller_priority", checks.choice(lines, "caller_priority", ("current", "own")))
    ini.single("FXAA on the DLSS stand-in's input, with an option only while it is on\n" + DOCS,
               "scene_fxaa", checks.scene_fxaa(lines, options))


def add_fault_finding(ini, lines):
    def rows(keys):
        return [" ".join(keys[i:i + 16]) for i in range(0, len(keys), 16)]

    keys, phase = checks.left_out(lines, "gpu_bisect", 256), checks.bisect_phase(lines)
    if keys:
        ini.section("A diagnostic: shaders whose work is left out in phases " + DOCS,
                    "gpu_bisect", rows(keys))
        ini.add("gpu_bisect_ms", *[phase] if phase else [])
        tell("gpu_bisect with %d shader(s)%s" % (len(keys), ", %d ms a phase" % phase
                                                 if phase else ""))
    keys = checks.left_out(lines, "gpu_skip", 64)
    ini.section("A diagnostic: shaders whose work is left out " + DOCS, "gpu_skip", rows(keys),
                "gpu_skip with %d shader(s)" % len(keys))
    ini.single("A diagnostic: a GPU timestamp before each draw and dispatch " + DOCS,
               "gpu_marks", checks.choice(lines, "gpu_marks", ("on", "off")))
    for key, words in FAULT_FINDING:
        ini.single("A diagnostic " + DOCS, key, either(lines, key, *words.split()))


def either(lines, key, *words):
    return checks.choice(lines, key, words, " or ".join(words))


def add_play(ini, prof, lines):
    """What is not about the picture: cores, rumble, online play, events."""
    core = either(lines, "fourth_core", "off", "on", "service", "shared",
                  "shared_alternate")
    ini.single("What of the game's process runs on the console's core 3\n" + DOCS,
               "fourth_core", core if core != "off" else None)

    gain = prof.get("vibration_gain", "")
    if gain and not (gain.isdigit() and 10 <= int(gain) <= 1000):
        die("vibration_gain must be a percent from 10 to 1000 (got %r)" % gain)
    ini.single("Rumble strength in percent, capped at full " + DOCS, "vibration_gain", gain)

    ini.single("The Online events setting's default " + DOCS, "online_events",
               either(lines, "online_events", "off", "on"))

    first_id = prof.get("local_comm_id", "").split(",")[0].strip()
    if first_id:
        try:
            first_id = "%016x" % int(first_id, 16)
        except ValueError:
            die("local_comm_id is not a hex number: %r" % first_id)
    ini.single("Local wireless: the ID used where the game asks for the default one\n"
               "(the NACP's first LocalCommunicationId, docs/profile.md).", "local_comm_id", first_id)

    events = checks.events(lines)
    ini.section("The game's events: the settings app's Event row " + DOCS, "event", events,
                "%d event line(s)" % len(events))


def nothing_lost(lines, ini):
    """Stops when a key of the profile did not get into the text: it is
    misspelled, or new and has no writer here."""
    written = ini.keys() | NOT_FOR_THE_CONSOLE
    lost = {}
    for at, key, _ in lines.rows:
        if key not in written:
            lost.setdefault(key, at)
    if lost:
        it = "it" if len(lost) == 1 else "them"
        die("game.ini would come out without %s. Correct %s in the profile, or write %s in "
            "ini_text" % (", ".join("%s (%s)" % found for found in sorted(lost.items())), it, it))
