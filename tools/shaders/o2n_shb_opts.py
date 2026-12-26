# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The command line of the shader build, and the files it names: register
caps, the host answers and the profile's shader replacements."""
import json
import os
import re
import sys

from o2n_shb_edit import EDIT
from o2n_shb_files import die
from o2n_shb_store import KEY
from o2n_shb_tools import ROOT, uam_path

sys.path.insert(0, os.path.join(ROOT, "tools", "host"))
from o2n_guard import Guard, NoRoom, default_jobs, step_back  # noqa: E402,F401

# The translator step the second version goes without.
HOIST_OFF = "QueryHostConditionalHoist"
SWAP_LINE = re.compile(r"(?:@(\S+) )?([0-9a-fA-F]{16}) ([0-9a-fA-F]{16})(?: .*)?")

FLAGS = {
    "--no-profile": ("no_profile", True),
    "--best-of-two": ("second", True),
    "--one-version": ("second", False),
    "--fix-pack": ("fix_pack", True),
}
# option: (attribute, how its value is read)
VALUED = {
    "--pack": ("pack", str),
    "--profile": ("profile", str),
    "--part-mib": ("part_mib", str),
    "--uam": ("uam", str),
    "--xlate": ("xlate", str),
    "--host": ("host", os.path.abspath),
    "-j": ("j", int),
    "--timeout": ("timeout", int),
    "--mem-gib": ("mem", lambda text: int(float(text) * (1 << 30))),
}
REPEATED = {"--keys": "keys", "--images": "images"}


def read_maxregs(path):
    """Register caps by key, from lines of a key and a count; # comments."""
    caps = {}
    with open(path) as stream:
        for number, text in enumerate(stream, 1):
            fields = text.partition("#")[0].split()
            if not fields:
                continue
            good = (len(fields) == 2 and KEY.fullmatch(fields[0]) and
                    fields[1].isdigit() and 16 <= int(fields[1]) <= 254)
            if not good:
                die("%s line %d: want '<16-hex-digit key> <registers 16..254>'" % (path, number))
            caps[fields[0]] = int(fields[1])
    return caps


def profile_swaps(profile):
    """The profile's shader_swap lines as {new key: ([old keys], source)}.
    The source is custom_shaders/<new key>.glsl, or .edit for an edit of the
    game's own shader (o2n_shb_edit.py), a version folder's copy before the
    game's; a source that is not there ends the build."""
    sys.path.insert(0, os.path.join(ROOT, "scripts"))
    import o2n_profile

    try:
        entries = o2n_profile.lines(profile)
    except o2n_profile.ProfileError as error:
        die(str(error))
    folders = [profile if os.path.isdir(profile) else os.path.dirname(profile)]
    if o2n_profile.versions(profile):
        own = o2n_profile.version_dir(profile)
        if own:
            folders.insert(0, own)
    swaps, absent = {}, set()
    for where, entry in entries:
        name, value = entry.split("=", 1)
        if name.strip() != "shader_swap":
            continue
        match = SWAP_LINE.fullmatch(" ".join(value.split(" #", 1)[0].split()))
        if match is None:
            die("%s: shader_swap must be '[@<option>] <key> <key> [note]'" % where)
        old, new = match.group(2).lower(), match.group(3).lower()
        if new in swaps:
            if old not in swaps[new][0]:
                swaps[new][0].append(old)
            continue
        places = [os.path.join(f, "custom_shaders", new + end)
                  for f in folders for end in (".glsl", EDIT)]
        source = next((p for p in places if os.path.isfile(p)), places[-2])
        if not os.path.isfile(source):
            absent.add(source)
        swaps[new] = ([old], source)
    if absent:
        die("the profile's shader_swap lines need these files, which are missing: %s" %
            ", ".join(sorted(absent)))
    return swaps


def read_host(path):
    try:
        with open(path) as stream:
            answers = json.load(stream)
    except (OSError, ValueError) as error:
        die("--host %s: %s" % (path, error))
    if not isinstance(answers, dict):
        die("--host %s: not a JSON object" % path)
    return answers


class Opts:
    """One build's settings. Later stages add what they read from the
    extraction (rows, image_lines, gs_masks) and the tool stamp (tools)."""

    def __init__(self, argv, usage):
        self.extract = self.work = None
        self.profile = self.pack = self.part_mib = self.uam = self.host = None
        self.no_profile = self.fix_pack = self.second = False
        self.keys, self.images, self.maxregs = [], [], {}
        self.j, self.timeout, self.mem = default_jobs(), 3600, None
        self.xlate = os.path.join(ROOT, "external", "xlate", "o2n_xlate.dll")
        self.label = ""  # put before "translated" and "compiled" in progress lines
        self._parse(argv, usage)
        self._check()

    def _parse(self, argv, usage):
        words = list(argv)
        folders = []
        while words:
            word = words.pop(0)
            if word in FLAGS:
                setattr(self, *FLAGS[word])
            elif word in VALUED or word in REPEATED or word == "--maxregs":
                if not words:
                    die("%s needs a value" % word)
                self._take(word, words.pop(0))
            elif word.startswith("-"):
                die("unknown option %s\n\n%s" % (word, usage))
            else:
                folders.append(word)
        if len(folders) != 2:
            sys.exit(usage)
        self.extract, self.work = folders

    def _take(self, option, value):
        if option in REPEATED:
            getattr(self, REPEATED[option]).append(value)
        elif option == "--maxregs":
            self.maxregs.update(read_maxregs(value))
        else:
            name, convert = VALUED[option]
            setattr(self, name, convert(value))

    def _check(self):
        if self.profile and self.no_profile:
            die("--profile and --no-profile contradict each other: give one of them")
        if not (self.profile or self.no_profile):
            die("give --profile games/<folder>, whose shader_swap lines belong in the pack, "
                "or --no-profile for a test build without them")
        self.swaps = profile_swaps(self.profile) if self.profile else {}
        self.host_answers = read_host(self.host) if self.host else {}
        # With the step off already there is nothing to build a second way.
        if self.host_answers.get(HOIST_OFF) is False:
            self.second = False
        self.uam = uam_path(ROOT, self.uam)
        for what, path in (("uam", self.uam), ("the translator", self.xlate)):
            if not os.path.exists(path):
                die("%s is not there (%s). 'make shader-tools' builds it" % (what, path))
        self.guard = Guard(self.j, self.mem, self.work,
                           lambda text: print("o2n_shbuild: " + text, flush=True))
