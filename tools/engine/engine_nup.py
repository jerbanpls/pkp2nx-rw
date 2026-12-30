# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""NUP containers: what one holds (nup-info) and writing the game's update out
of one as a dump folder (nup), with tools/host/o2n_nup.py."""
import json
import os
import re
import shutil
import sys

import engine_core as core
import engine_dumps as dumps
import engine_profiles as profiles
import engine_tools as tools

# What helps, for each error code of o2n_nup.py.
_AGAIN = "Choose the NUP file again."
WINDOWS_PATH_END = 260
_ELSEWHERE = "Extract to another folder."
NUP_FIX = {
    "bad_nup": "The file is damaged or not complete: copy or make it again.",
    "no_file": _AGAIN,
    "io": "Check that the drive is connected, then try again.",
    "exists": _ELSEWHERE,
    "no_write": _ELSEWHERE,
    "in_use": "Wait until the scan is over, then extract to the same folder again: it goes on "
              "where it stopped.",
    "no_room": "Free some space, or extract to a folder on another drive.",
    "no_package": "Choose a NUP of the version that the profile is made for.",
    "no_code": "Choose a NUP that holds the whole game or update.",
    "no_romfs": "Choose a NUP that also holds the base game.",
    "other_game": "Choose a NUP of this game.",
    "several_programs": "Extract it by hand: tools/host/o2n_nup.py with --title-id says which "
                        "program (docs/usage.md).",
}
_PROGRESS = re.compile(r"o2n_nup: progress (\d+) (\d+)$")
_ERROR = re.compile(r"o2n_nup: error: (\w+): (.*)")


# --- running the tool ------------------------------------------------------------

def nup_python(need_zstd=True):
    """A Python for o2n_nup.py: one that reads zstd; without one, this one
    when zstd is not needed, else None."""
    return tools.zstd_python() or (None if need_zstd else sys.executable)


def nup_tool(argv, progress=None, need_zstd=True):
    """The JSON answer of o2n_nup.py; its error is raised as a Failure."""
    python = nup_python(need_zstd)
    if python is None:
        raise core.Failure("no_zstd", "Reading a NUP needs Python's zstd module.",
                           "Under Setup, press Set It Up for the shader extractor's Python: it "
                           "brings the module. Python 3.14 or newer has it already.")
    tool = os.environ.get("O2N_NUP") or \
        os.path.join(core.OWN_REPO, "tools", "host", "o2n_nup.py")
    program = core.Running(core.python_argv(python, "-u", tool, *argv, "--json"))
    answer, error = None, None
    for line in program:
        step = _PROGRESS.match(line)
        if step:
            if progress:
                progress(*map(int, step.groups()))
            continue
        if line.startswith("{"):
            try:
                answer = json.loads(line)
                continue
            except ValueError:
                pass
        said = _ERROR.match(line)
        if said:
            error = said.groups()  # the failure says it, once
        else:
            core.say(line)
    if program.code or answer is None:
        code, text = error or ("nup_failed", "o2n_nup.py ended with exit %d" % program.code)
        raise core.Failure(code, "%s%s." % (text[:1].upper(), text[1:]),
                           NUP_FIX.get(code, core.SEE_ACTIVITY))
    return answer


def cmd_nup_info(args):
    core.usage(args, 1, "usage: nup-info <file.nup>")
    return nup_tool(["info", core.full(args[0])], need_zstd=False)


# --- extracting ---------------------------------------------------------------------

def nup_folder_name(nup):
    """The dump folder's name: the file's without .nup. A file without that
    ending must not get its own name."""
    name = os.path.basename(nup)
    stem, ending = name[:-4], name[-4:]
    return stem if stem and ending.lower() == ".nup" else name + " (extracted)"


def _paths(args):
    nup = core.full(args[1])
    if not os.path.isfile(nup):
        if os.name == "nt" and len(nup) >= WINDOWS_PATH_END:
            raise core.Failure("no_file", "The full path of this NUP has %d characters. Windows "
                               "opens it only with fewer than %d." % (len(nup), WINDOWS_PATH_END),
                               "Move the file to a folder with a short name, for example C:\\Pokopia, "
                               "and choose it there.")
        kind = "is a folder, not a NUP file" if os.path.isdir(nup) else "is not there"
        raise core.Failure("no_file", "%s %s." % (nup, kind), _AGAIN)
    parent = core.full(args[2]) if len(args) == 3 else os.path.dirname(nup)
    return nup, os.path.join(parent, nup_folder_name(nup))


def _versions_held(nup, info):
    """{number: bytes} of the game's packages in a NUP."""
    held = {}
    for package in nup_tool(["info", nup], need_zstd=False)["packages"]:
        if package["kind"] not in ("base", "update") or package["empty"]:
            continue
        number = 0 if package["kind"] == "base" else package["version"]
        held[number] = held.get(number, 0) + max(1, package["bytes"])
    if held:
        return held
    wanted = profiles.made_for(info)
    raise core.Failure("no_package", "This NUP holds no game; the profile is made for %s." %
                       wanted, "Choose a NUP of %s." % wanted)


def _choose(number):
    return [] if number is None else ["--version", str(number)]


class _Extraction:
    """One nup command: what it writes, so that a NUP of another build leaves
    nothing of it behind."""

    def __init__(self, folder, info, nup, out):
        self.info, self.nup, self.out = info, nup, out
        self.several = info["several_versions"]
        self.place = profiles.profile_dir(folder)
        self.created = {}  # number -> the package folder this run made
        self.all_new = not os.path.lexists(out)

    def extract(self, number, *options, progress=None):
        return nup_tool(["extract", self.nup, self.out, *options, *_choose(number)], progress)

    def drop(self, number):
        made = self.created.pop(number, None)
        if not made:
            return
        shutil.rmtree(made, ignore_errors=True)
        try:
            os.rmdir(os.path.dirname(made))  # updates/, once empty
        except OSError:
            pass

    def drop_all(self):
        if self.all_new:
            shutil.rmtree(self.out, ignore_errors=True)
        for number in list(self.created):
            self.drop(number)

    def refuse_wrong(self, result, version):
        pm = core.profile_mod()
        try:
            differs = pm.dump_mismatch(self.place, result["exefs"], version)
        except pm.ProfileError as e:
            raise core.Failure("bad_profile", str(e))
        if not differs:
            return
        self.drop_all()
        wanted = self.info["version"] if version is None else version
        message = pm.wrong_update(wanted, self.info["version_names"].get(str(wanted)))
        raise core.Failure("wrong_update", "%s Its %s is another build." %
                           (message.replace("This dump", "This NUP"), differs),
                           NUP_FIX["no_package"])

    def code_first(self, numbers):
        """Writes each package's code and looks which version of the profile
        it is, so that nothing large is written for another build. Returns
        {version (None: the profile's only one): the package's number}."""
        pm = core.profile_mod()
        use = {}
        for number in numbers:
            folder = None
            if number is not None:
                folder = os.path.join(self.out, "updates", str(number)) if number \
                    else os.path.join(self.out, "base")
            fresh = folder is not None and not os.path.lexists(folder)
            result = self.extract(number, "--only", "exefs")
            if fresh:
                self.created[number] = result["folder"]
            if not self.several:
                self.refuse_wrong(result, None)
                use[None] = number
                continue
            version = pm.matching_version(self.place, result["exefs"])
            if version is None or pm.dump_mismatch(self.place, result["exefs"], version):
                self.drop(number)  # such as the 1.0.0 base game of an update
                continue
            if version in use:
                self.drop(use[version])
            use[version] = number
        return use


def _bar(done, total):
    core.progress("nup", done, total, "bytes", "Extracting")


def _extract_all(run, use, weights):
    """Writes the chosen packages; with more than one, the progress counts
    each one's share of the whole."""
    versions = sorted(use) if run.several else [None]
    share = {version: weights.get(number, 0) for version, number in use.items()}
    total = sum(share.values())
    before, results = 0, []
    for version in versions:
        def report(done, whole, version=version, before=before):
            if len(versions) == 1:
                _bar(done, whole)
            else:
                _bar(before + share[version] * done // max(1, whole), total)

        result = run.extract(use[version], progress=report)
        run.refuse_wrong(result, version)  # NRO modules are checked in the RomFS
        results.append(result)
        before += share.get(version, 0)
    return versions, results


def _nothing_fits(info, numbers):
    held = core.listing(map(profiles.version_name, numbers))
    wanted, newer = profiles.made_for(info), profiles.too_new(info, *numbers)
    return core.Failure("no_package", "This NUP holds %s, but not %s, the ones the profile is "
                        "made for.%s" % (held, wanted, newer), "Choose a NUP of %s." % wanted)


def cmd_nup(args):
    """<parent>/<the NUP's name>/updates/<version>/ gets the exefs and romfs of
    the update the profile is made for, which becomes the game's dump."""
    if len(args) not in (2, 3):
        raise core.Failure("usage", "usage: nup <folder> <file.nup> [<parent folder>]")
    folder = args[0]
    info = profiles.game_info(folder)
    nup, out = _paths(args)
    core.progress("nup", 0, 0, "bytes", "Reading the NUP")
    run = _Extraction(folder, info, nup, out)
    # Several versions: every game package, since the code and not the number
    # says which of them are the profile's.
    weights = _versions_held(nup, info) if run.several else {}
    numbers = sorted(weights) if run.several else [info["version"]]
    use = run.code_first(numbers)
    if not use:
        run.drop_all()
        raise _nothing_fits(info, numbers)
    versions, results = _extract_all(run, use, weights)
    newest = results[-1]
    exefs = newest["exefs"]
    dumps.cmd_set_local([folder, "exefs=" + exefs])
    return {"exefs": exefs, "root": profiles.dump_root(exefs), "folder": newest["folder"],
            "bytes": sum(r["bytes"] for r in results),
            "written": sum(r["written"] for r in results),
            "versions": versions if run.several else [r["version"] for r in results],
            "addons": sorted({a for r in results for a in r.get("addons", [])})}
