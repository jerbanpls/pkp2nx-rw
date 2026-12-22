# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The LSFG cache: preparing and checking it on this computer, and putting it
on the card. Paths and tool output stay out of reports."""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import engine_card as cards
import engine_core as core

DLL_LIMIT = 256 << 20
CARD_FOLDER = "/lsfg/cache"
_SHOWN_TARGET = "/switch/pkp2nx/lsfg/cache/"


def _tool(name):
    end = ".exe" if os.name == "nt" and name == "o2n-lsfg-verify" else ""
    return Path(core.REPO) / "external/bin" / (name + end)


def _run(tool, *params):
    """What a tool prints, "" when it failed."""
    try:
        ran = subprocess.run([str(tool), *map(str, params)], stdin=subprocess.DEVNULL,
                             stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=600,
                             creationflags=core.NO_WINDOW)
    except (OSError, subprocess.TimeoutExpired):
        raise core.Failure("lsfg_host", "The LSFG tool could not run on this computer.",
                           "Check the toolkit for this platform and try again.") from None
    if ran.returncode:
        return ""
    return os.fsdecode(ran.stdout).strip()


def _is_the_dll(path):
    return path.is_file() and path.name.lower() == "lossless.dll" \
        and 0 < path.stat().st_size <= DLL_LIMIT


def _prepare(dll):
    """A new cache from the player's own DLL, in a private folder."""
    if not _is_the_dll(dll):
        raise core.Failure("lsfg_dll", "Select Lossless.dll from your licensed installation.")
    prep = _tool("o2n-lsfg-prep")
    if not (sys.platform.startswith("linux") and prep.is_file()):
        raise core.Failure("lsfg_prep", "Generation needs the Linux preparation tool.",
                           "Build scripts/build-lsfg-prep.sh on Linux or import a prepared cache.")
    private = Path(core.REPO) / "private"
    if private.is_symlink():
        raise core.Failure("lsfg_folder", "Choose a checkout with a local private folder.")
    private.mkdir(mode=0o700, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="lsfg-", dir=private))
    report = _run(prep, "--dll", dll, "--out", work)
    made = [line[len("cache: "):] for line in report.splitlines() if line.startswith("cache: ")]
    if len(made) == 1:
        cache = Path(made[0])
        if cache.parent == work and re.fullmatch("[a-f0-9]{64}", cache.name):
            return cache
    raise core.Failure("lsfg_compile", "Preparation failed or the DLL version is unsupported.",
                       "Check your licensed installation or import a prepared cache.")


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
    if kind == "dll":
        cache = _prepare(cache)
    if not (cache.is_dir() and (cache / "manifest.bin").is_file()):
        raise core.Failure("lsfg_layout",
                           "Choose the folder directly containing manifest.bin and the modules.")
    checked = re.fullmatch(r"([1-9]\d*) ([1-9]\d*)", _run(verify, cache))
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
    sd, card = cards.open_card(via)
    try:
        return stager.stage_lsfg_cache(card, cache, target_dir=sd.ROOT + CARD_FOLDER,
                                       verify_bin=verify if verify.is_file() else None)
    except stager.StageError as e:
        raise core.Failure("lsfg_install", str(e),
                           "Check free space and target connection, then retry.") from None
    finally:
        card.close()


def cmd_lsfg_status(args, via):
    stager = _stager()
    sd, card = cards.open_card(via)
    try:
        return stager.inspect_lsfg_cache(card, sd.ROOT + CARD_FOLDER)
    finally:
        card.close()
