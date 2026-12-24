# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""What this computer has for each step (doctor), and the builds that need it:
the game's title and Ounce2NX itself."""
import os
import re
import subprocess
import sys
import time

import engine_core as core
import engine_profiles as profiles
import engine_tools as tools
import engine_work as work

# A computer sold with 16 GB: firmware and graphics keep some of it, so the
# system reports less.
SHADER_MEMORY = 14 << 30
_GIB = 1 << 30
_BUILD_PARTS = ("PKP2NX.nro", "PKP2NX-Rescue.nro", "switch-files.json")
_ERROR_FIRST = re.compile(r": (fatal )?error:|^FAILED:|^CMake Error")
_ERROR_WORDS = re.compile(r"error|fail|not found|missing", re.I)
_MAKE_ECHO = re.compile(r"\S*make(\[\d+\])?: \*\*\*")


# --- memory -------------------------------------------------------------------------

def _memory_linux():
    with open("/proc/meminfo") as f:
        for line in f:
            name, _, rest = line.partition(":")
            if name == "MemTotal":
                return int(rest.split()[0]) * 1024
    return None


def _memory_windows():
    import ctypes
    long_fields = ("total", "avail", "page_total", "page_avail", "virtual_total",
                   "virtual_avail", "extended")

    class Status(ctypes.Structure):
        _fields_ = [("size", ctypes.c_ulong), ("load", ctypes.c_ulong)] + \
            [(name, ctypes.c_ulonglong) for name in long_fields]

    status = Status(size=ctypes.sizeof(Status))
    ok = ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status))
    return status.total if ok else None


def _memory_mac():
    asked = subprocess.run(["sysctl", "-n", "hw.memsize"], capture_output=True, text=True)
    return int(asked.stdout.strip())


def total_memory():
    """Bytes of RAM, or None."""
    if sys.platform.startswith("linux"):
        ask = _memory_linux
    elif os.name == "nt":
        ask = _memory_windows
    elif sys.platform == "darwin":
        ask = _memory_mac
    else:
        return None
    try:
        return ask()
    except (OSError, ValueError, AttributeError):
        return None


# --- the checks -----------------------------------------------------------------------

def check(cid, title, needed_for, ok, detail, fix_key=None, warn=False, optional=False):
    """One row of doctor. warn and optional say what a failure means."""
    status = "ok" if ok else "warn" if warn else "optional" if optional else "missing"
    return {"id": cid, "title": title, "for": needed_for, "status": status, "detail": detail,
            "fix": "" if ok else tools.fix_for(fix_key or cid)}


def _built(*names):
    return core.repo_path("build", *names)


def _python():
    version = sys.version_info
    return check("python", "Python", ["all"], version >= (3, 10), "%d.%d.%d" % version[:3])


def _keys():
    path = tools.keys_path()
    if not os.path.isfile(path):
        good, detail = False, "no keyset at %s" % path
    else:
        try:
            names = tools.keys_names(path)
        except OSError as e:
            good, detail = False, "%s cannot be read (%s)" % (path, e)
        else:
            good = "header_key" in names and \
                any(n.startswith("key_area_key_application_") for n in names)
            detail = path if good else "%s has no header_key or application key area keys" % path
    return check("keys", "Console keyset", ["nsp"], good, detail)


def _title_tools():
    nso = _built("pkp2nx-game.nso")
    have = os.path.isfile(nso)
    yield check("runtime", "PKP2NX runtime", ["nsp"], have,
                nso if have else "not built yet (build/pkp2nx-game.nso)")
    ready = all(os.path.isfile(_built(name)) for name in _BUILD_PARTS)
    yield check("settings_app", "Settings and Rescue", ["push"], ready,
                _built("PKP2NX.nro") if ready else
                "Build or fetch the complete Switch toolkit.")
    hac = tools.hacbrewpack()
    yield check("hacbrewpack", "hacBrewPack", ["nsp"], bool(hac), hac or "not found")
    missing = [name for name in ("npdmtool", "nacptool") if not tools.switch_tool(name)]
    yield check("switch_tools", "npdmtool and nacptool", ["nsp"], not missing,
                "missing: " + ", ".join(missing) if missing else "found")


def _source_tools():
    if core.platform_name() == "windows":
        return  # cmd_build_app does not build there
    home = tools.devkitpro_dir()
    gcc = tools.devkit_program("devkitA64", "aarch64-none-elf-gcc")
    absent = "no devkitA64 in %s" % home if home else "not installed"
    yield check("devkitpro", "devkitPro (devkitA64)", ["source"], bool(gcc), gcc or absent,
                optional=True)
    for name in ("make", "cmake", "ninja"):
        path = tools.which_any(name)
        yield check(name, name, ["source"], bool(path), path or "not found",
                    fix_key="devkitpro", optional=True)


def _translator():
    uam = core.shbuild_mod().uam_path(core.REPO)
    xlate = core.repo_path("external", "xlate", "o2n_xlate.dll")
    has_uam, has_xlate = os.path.isfile(uam), os.path.isfile(xlate)
    # The one that is missing is named: a found compiler alone reads as done.
    if has_uam and has_xlate:
        detail = ", ".join((uam, xlate))
    elif has_uam:
        detail = "the translator is not built yet"
    elif has_xlate:
        detail = "the compiler is not built yet"
    else:
        detail = "not built yet"
    return check("shader_tools", "Shader translator and compiler", ["shaders"],
                 has_uam and has_xlate, detail)


def _newest_dotnet(dotnet):
    """The newest major version of the .NET runtime, or ""."""
    try:
        listed = core.captured([dotnet, "--list-runtimes"], timeout=20).stdout
    except (OSError, subprocess.SubprocessError):
        return ""
    found = re.findall(r"Microsoft\.NETCore\.App (\d+)\.", listed)
    return max(found, key=int, default="")


def _dotnet():
    title = ".NET runtime"
    # The prebuilt translator carries its own; only a self-built one needs the
    # system's.
    if tools.translator_has_runtime():
        return check("dotnet", title, ["shaders"], True, "bundled")
    dotnet = tools.which_any("dotnet")
    version = _newest_dotnet(dotnet) if dotnet else ""
    return check("dotnet", title, ["shaders"], bool(version) and int(version) >= 10,
                 "version %s" % version if version else dotnet or "not found")


def _extractor_python():
    good, detail = tools.shader_python_problem(tools.shader_python())
    return check("shader_python", "Shader extractor's Python", ["shaders"], good, detail)


def _memory():
    memory = total_memory()
    return check("memory", "Memory", ["shaders"], bool(memory) and memory >= SHADER_MEMORY,
                 "%.0f GB" % (memory / _GIB) if memory else "unknown",
                 warn=bool(memory) and memory < SHADER_MEMORY)


def _room():
    top = work.work_root()
    free = work.free_bytes(top)
    known = free is not None
    return check("work", "Room for shader work", ["shaders"], known and free >= work.WORK_FREE,
                 "%.0f GB free in %s" % (free / _GIB, top) if known else "cannot read %s" % top,
                 warn=known)


def _output():
    out = core.profile_mod().output_root()
    problem = work.output_problem()
    if problem:
        detail = problem
    elif out:
        detail = "%s (titles in titles/, shader packs in packs/)" % out
    else:
        detail = "not chosen: titles go to %s, shader packs to the work folder" % _built("games")
    return check("output", "Output folder", ["nsp", "shaders"], not problem, detail)


def _ffmpeg():
    path, problem = tools.ffmpeg_check()
    return check("ffmpeg", "ffmpeg with VP9", ["movies"], not problem, problem or path,
                 optional=True)


def _usb():
    system = core.platform_name()
    if system == "windows":
        helper = core.script("o2n_card", "o2n_card.py").win_mtp_helper(core.REPO)
        ready = os.path.isfile(helper)
        return check("usb", "USB transfer (MTP)", ["usb"], ready,
                     "Windows Portable Devices (WPD)" if ready else "o2n-mtp.exe not found",
                     optional=True)
    linux = system == "linux"
    gio = tools.which_any("gio") if linux else None
    absent = "not found" if linux else "not available on this system"
    return check("usb", "USB copies (gio)", ["usb"], bool(gio), gio or absent, optional=True)


def _console():
    via = (os.environ.get("O2N_VIA") or "ftp").strip()
    title = "Console address"
    if via != "ftp":
        detail = "not needed: copies go over USB" if via in ("usb", "mtp") else \
            "not needed: copies go to a card folder"
        return check("console", title, ["push"], True, detail)
    host = os.environ.get("O2N_FTP_HOST") or os.environ.get("O2N_DEVICE_IP")
    if not host:
        detail = "not set"
    elif "O2N_FTP_HOST" in core.from_env_file:
        detail = "set in the checkout's .env"
    else:
        detail = "set"
    return check("console", title, ["push"], bool(host), detail)


def doctor_checks():
    """Every row, in the order the front end shows them."""
    return [_python(), _keys(), *_title_tools(), *_source_tools(), _translator(), _dotnet(),
            _extractor_python(), _memory(), _room(), _output(), _ffmpeg(), _usb(), _console()]


# --- build-nsp ------------------------------------------------------------------------

def cmd_build_nsp(args):
    core.usage(args, 1, "usage: build-nsp <folder>")
    if core.REPO != core.OWN_REPO:
        raise core.Failure("other_repo", "build-nsp builds in this checkout only")
    folder = args[0]
    place = profiles.profile_dir(folder)
    work.check_output()
    profiles.refuse_wrong_dump(profiles.game_info(folder))
    core.progress("nsp", 0, 1, "steps", "Packing the title")
    packer = core.pack_game()
    with core.scripts_output():
        packer.cmd_pack([place])
    nsp = profiles.nsp_path(profiles.game_info(folder))
    # On the disk before a copy: WSL may stop as soon as the app closes.
    getattr(os, "sync", lambda: None)()
    core.progress("nsp", 1, 1, "steps", "Packed")
    return {"nsp": nsp, "size": os.path.getsize(nsp)}


# --- build-app ----------------------------------------------------------------------

def build_env():
    """The environment scripts/env.sh sets up for a build."""
    home = tools.devkitpro_dir()
    devkit_a64 = os.path.join(home, "devkitA64")
    path = [os.path.join(home, "tools", "bin"), os.path.join(devkit_a64, "bin"),
            os.environ.get("PATH", "")]
    return {**os.environ, "DEVKITPRO": home, "DEVKITARM": os.path.join(home, "devkitARM"),
            "DEVKITA64": devkit_a64, "PATH": os.pathsep.join(path)}


def _app_step(text):
    core.progress("app", 0, 0, "steps", text)  # how long is not known


def stream(argv, env, step):
    """Runs a build step, its output as log lines. It stays in this process
    group, so that a stop ends it too."""
    _app_step(step)
    tail, first, reported = [], None, 0.0
    program = core.Running(argv, env=env)
    for raw in program:
        line = core.redact(raw)
        core.emit("log", level="info", text=line)
        tail = tail[-39:] + [line]
        if first is None and _ERROR_FIRST.search(line):
            first = line  # the first compiler or build tool error is the cause
        if time.time() - reported > 0.25:
            reported = time.time()
            _app_step("%s: %s" % (step, line[:90]))
    if not program.code:
        return
    # make's own "*** ... Error 2" only repeats that something failed.
    errors = [line for line in tail
              if _ERROR_WORDS.search(line) and not _MAKE_ECHO.match(line)]
    why = first or (errors or tail or ["exit %d" % program.code])[-1]
    raise core.Failure("build_failed", "%s stopped: %s" % (step, why), core.SEE_ACTIVITY)


def cmd_build_app(args):
    """The runtime and settings app from source: scripts/bootstrap.sh checks
    devkitPro, fetches borealis once and ends with make app."""
    core.usage(args, 0, "usage: build-app")
    if os.name == "nt":
        raise core.Failure("not_supported", "The app builds Ounce2NX from source on Linux and "
                           "macOS only.", "Build it by hand (docs/building.md).")
    checks = {c["id"]: c for c in doctor_checks()}
    missing = [checks[i]["title"] for i in ("devkitpro", "make", "cmake", "ninja")
               if checks.get(i, {}).get("status") != "ok"]
    if missing:
        raise core.Failure("no_tools", "Missing: %s." % ", ".join(missing),
                           tools.fix_for("devkitpro"))
    stream(["bash", os.path.join("scripts", "bootstrap.sh")], build_env(), "Building")
    made = {key: _built(name) for key, name in
            (("runtime", "pkp2nx-game.nso"), ("settings_app", "PKP2NX.nro"),
             ("rescue", "PKP2NX-Rescue.nro"), ("inventory", "switch-files.json"))}
    gone = [path for path in made.values() if not os.path.isfile(path)]
    if gone:
        raise core.Failure("build_failed", "The build ended without %s." % " and ".join(gone),
                           core.SEE_ACTIVITY)
    core.progress("app", 1, 1, "steps", "Built")
    return made
