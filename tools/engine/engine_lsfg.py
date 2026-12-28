# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The LSFG cache: preparing and checking it on this computer, and putting it
on the card. Paths stay out of reports, and what a tool says goes to the log."""
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

import engine_card as cards
import engine_core as core

DLL_LIMIT = 256 << 20
CARD_FOLDER = "/lsfg/cache"
_SHOWN_TARGET = "/switch/pkp2nx/lsfg/cache/"


def _tool(name):
    end = ".exe" if os.name == "nt" else ""
    return Path(core.REPO) / "external/bin" / (name + end)


# "prepare failed (error N)" of o2n-lsfg-prep, when the DLL has other shaders
# than the ones it knows: unsupported, shader_set_unknown,
# shader_interface_mismatch (lsfg/common/error.hpp).
_PREP_ERROR = re.compile(r"prepare failed \(error (\d+)\)")
_OTHER_VERSION = (0x6, 0x20001, 0x20002)


def _run(tool, *params):
    """(what a tool prints, "" when it failed; what it says on stderr). The
    end of the latter is logged when it failed."""
    try:
        ran = subprocess.run([str(tool), *map(str, params)], stdin=subprocess.DEVNULL,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=600,
                             creationflags=core.NO_WINDOW)
    except (OSError, subprocess.TimeoutExpired):
        raise core.Failure("lsfg_host", "The LSFG tool could not run on this computer.",
                           "Check the toolkit for this platform and try again.") from None
    said = ran.stderr.decode("utf-8", "replace").strip()
    if not ran.returncode:
        return os.fsdecode(ran.stdout).strip(), said
    for path in map(str, params):
        said = said.replace(path, os.path.basename(path))
    for line in said.splitlines()[-10:]:
        core.say("%s: %s" % (tool.stem, line), "warn")
    core.say("%s ended with exit %d" % (tool.stem, ran.returncode), "warn")
    return "", said


def _is_the_dll(path):
    if not (path.is_file() and path.name.lower() == "lossless.dll" and path.stat().st_size <= DLL_LIMIT):
        return False
    with open(path, "rb") as f:
        return f.read(2) == b"MZ"  # a program file of Windows at all


def _drop_work(private, but=None):
    """The work folders of earlier checks go. Only what _prepare made: folders
    of its naming with nothing but a cache in them."""
    for place in private.glob("lsfg-*"):
        if place != but and re.fullmatch(r"lsfg-[a-z0-9_]{8}", place.name) \
                and place.is_dir() and not place.is_symlink() \
                and all(re.fullmatch("[a-f0-9]{64}|key.txt", p.name) for p in place.iterdir()):
            shutil.rmtree(place, ignore_errors=True)


def _prepare(dll):
    """A new cache from the player's own DLL, in a private folder."""
    if not _is_the_dll(dll):
        raise core.Failure("lsfg_dll", "This is not the Lossless.dll of Lossless Scaling.",
                           "Choose the file with that name in the folder of your own copy.")
    prep = _tool("o2n-lsfg-prep")
    if not prep.is_file():
        raise core.Failure("lsfg_prep", "The program that makes the files is missing.",
                           "Fetch the latest toolkit or build it with "
                           "scripts/build-lsfg-prep.sh.")
    private = Path(core.REPO) / "private"
    if private.is_symlink():
        raise core.Failure("lsfg_folder", "Choose a checkout with a local private folder.")
    private.mkdir(mode=0o700, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="lsfg-", dir=private))
    try:
        return _prepared(prep, dll, work)
    except BaseException:
        shutil.rmtree(work, ignore_errors=True)
        raise


def _prepared(prep, dll, work):
    report, said = _run(prep, "--dll", dll, "--out", work)
    made = [line[len("cache: "):] for line in report.splitlines() if line.startswith("cache: ")]
    if len(made) == 1:
        cache = Path(made[0])
        if cache.parent == work and re.fullmatch("[a-f0-9]{64}", cache.name):
            return cache
    error = _PREP_ERROR.search(said)
    if error and int(error.group(1)) in _OTHER_VERSION:
        raise core.Failure("lsfg_version", "This version of Lossless.dll is not supported yet.",
                           "Use the Lossless.dll of an older Lossless Scaling version you have, "
                           "or import a prepared cache.")
    raise core.Failure("lsfg_compile", "The cache could not be prepared from this DLL.",
                       "Check your installation of Lossless Scaling, or import a prepared cache. "
                       + core.SEE_ACTIVITY)


def cmd_lsfg_preview(args):
    """Local work only: prepares (from a DLL) or takes a cache and has it
    checked."""
    if len(args) != 2 or args[0] not in ("dll", "cache") or not args[1]:
        raise core.Failure("usage", "Choose a licensed DLL or a prepared cache folder.")
    kind, chosen = args
    verify = _tool("o2n-lsfg-verify")
    if not verify.is_file():
        raise core.Failure("lsfg_reader", "The native cache reader is missing.",
                           "Fetch the latest toolkit or build it with "
                           "scripts/build-lsfg-verify.sh.")
    cache = Path(chosen).absolute()
    if kind == "cache":
        return _checked(verify, cache)
    cache = _prepare(cache)
    try:
        answer = _checked(verify, cache)
    except BaseException:
        shutil.rmtree(cache.parent, ignore_errors=True)
        raise
    _drop_work(cache.parent.parent, but=cache.parent)
    return answer


def _checked(verify, cache):
    """The answer for a whole cache."""
    if not (cache.is_dir() and (cache / "manifest.bin").is_file()):
        raise core.Failure("lsfg_layout",
                           "Choose the folder directly containing manifest.bin and the modules.")
    checked = re.fullmatch(r"([1-9]\d*) ([1-9]\d*)", _run(verify, cache)[0])
    if not checked:
        raise core.Failure("lsfg_cache", "Incomplete, corrupt or incompatible cache.",
                           "Prepare a new 720p performance cache with the current tool.")
    count, size = (int(number) for number in checked.groups())
    return {"files": count, "bytes": size, "target": _SHOWN_TARGET, "dir": str(cache),
            "preview": f"720p 2x | {count} files | {size:,} bytes | {_SHOWN_TARGET}"}


def _stager():
    return core.script("o2n_lsfg_stage", "o2n_lsfg_stage.py")


def cmd_lsfg_install(args, via):
    """Stages a checked cache onto the card."""
    if len(args) != 1 or not args[0]:
        raise core.Failure("usage", "Validate a cache folder first.")
    cache = Path(args[0]).absolute()
    verify = _tool("o2n-lsfg-verify")
    stager = _stager()

    def install(sd, card):
        return stager.stage_lsfg_cache(card, cache, target_dir=sd.ROOT + CARD_FOLDER,
                                       verify_bin=verify if verify.is_file() else None)

    try:
        return cards.with_card(via, install)
    except stager.StageError as e:
        raise core.Failure("lsfg_install", core.redact(str(e)),
                           "Check free space and target connection, then retry.") from None
    except subprocess.TimeoutExpired:
        raise core.Failure("lsfg_host", "Checking the cache took too long.",
                           "Close other programs, then try again.") from None


def cmd_lsfg_status(args, via):
    stager = _stager()
    return cards.with_card(
        via, lambda sd, card: stager.inspect_lsfg_cache(card, sd.ROOT + CARD_FOLDER))
