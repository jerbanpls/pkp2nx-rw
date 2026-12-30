# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The programs a build needs: where they are on this computer, and what to
tell the player when one is missing."""
import os
import shutil
import subprocess
import sys

import engine_core as core

# What helps, by the thing that is missing: one sentence for every system, or
# one per system ("any" for those not named).
_RELEASE = "Part of a release's prebuilt tools; or "
_NEEDS = "'make app' (needs devkitPro, cmake and ninja)"
_DKP_PACMAN = ("devkitPro pacman: devkitpro.org/wiki/Getting_Started, then "
               "'sudo dkp-pacman -S switch-dev deko3d uam'")
# The app does not build from source on Windows (cmd_build_app).
_OWN_TOOLS = "Part of the app's own tools: under Setup, press Use It at this app's version"
_FROM_SOURCE = {
    "windows": _OWN_TOOLS,
    "any": _RELEASE + "build it from source: Build PKP2NX Itself, or " + _NEEDS,
}
_DOTNET = "The .NET 10 runtime from dot.net"

HELP = {
    "python": "Python 3.10 or newer: python.org, or your system's package manager",
    "keys": "Dump the keyset of your own console (Lockpick_RCM) and choose the file. It never "
            "leaves this computer",
    "runtime": _FROM_SOURCE,
    "settings_app": _FROM_SOURCE,
    # The same for a page other than Setup, where that group is not in sight.
    "settings_app_elsewhere": {
        "windows": _OWN_TOOLS,
        "any": _RELEASE + "build it from source: Build PKP2NX Itself under Setup, or " + _NEEDS,
    },
    "hacbrewpack": {
        "linux": _RELEASE + "run scripts/build-hacbrewpack.sh (needs git, make and a C compiler)",
        "any": _RELEASE + "build hacBrewPack and set O2N_HACBREWPACK to it",
    },
    "switch_tools": _RELEASE + "devkitPro's switch-tools",
    "devkitpro": {
        "linux": _DKP_PACMAN,
        "macos": _DKP_PACMAN,
    },
    "shader_tools": _RELEASE + "build them with 'make shader-tools' (needs meson, a C++ "
                               "compiler, Python's mako and the .NET 10 SDK)",
    "dotnet": {
        "linux": _DOTNET + ", or your system's package manager",
        "windows": _DOTNET,
        "macos": _DOTNET,
    },
    "shader_python": "Set it up: a Python of its own with the packages in "
                     "tools/shaders/requirements.txt",
    "memory": "Shader packs build best with 16 GB of memory. With less it takes longer, and the "
              "build pauses when other programs need the memory",
    "work": "A game of 130,000 shaders needs about 17 GB while its pack is built: choose a work "
            "folder on a larger drive",
    "output": "Choose a folder outside the checkout, or its private folder",
    "ffmpeg": {
        "linux": "Install ffmpeg with your system's package manager; it needs libvpx (VP9)",
        "macos": "Install ffmpeg with Homebrew (brew install ffmpeg) or MacPorts",
        "windows": "The Windows app brings its own ffmpeg: under Setup, press Use It at this app's "
                   "version. If that button is not there, put ffmpeg with libvpx (VP9) on the PATH",
    },
    "usb": {
        "linux": "Install gio (part of GLib) and gvfs with its MTP support, or use FTP",
        "windows": "Install the Windows toolkit or run ./scripts/build-mtp.sh in MSYS2 UCRT64",
        "any": "Use FTP or a card reader on this system",
    },
    # The card, by the way it is reached.
    "console": "Start an FTP app on the console (for example ftpd) and enter the address it shows",
    "console_usb": "Start a USB file transfer app (MTP) on the console and plug the cable in",
    "console_folder": "Choose the SD card in a card reader, or the folder that stands in for it",
}


def fix_for(key):
    help_ = HELP.get(key, "")
    if isinstance(help_, dict):
        help_ = help_.get(core.platform_name()) or help_.get("any", "")
    return help_


# --- finding programs -------------------------------------------------------

def which_any(*names):
    return next(filter(None, map(shutil.which, names)), None)


def _program(folder, name):
    """folder/name, or with .exe: the one that is there."""
    for file in (name, name + ".exe"):
        path = os.path.join(folder, file)
        if os.path.isfile(path):
            return path
    return None


def toolkit_program(name):
    return _program(core.repo_path("external", "bin"), name)


def devkitpro_dir():
    usual = "C:\\devkitPro" if os.name == "nt" else "/opt/devkitpro"
    folder = os.environ.get("DEVKITPRO") or usual
    return folder if os.path.isdir(folder) else None


def devkit_program(folder, name):
    """A program in a folder of devkitPro ("tools", "devkitA64")."""
    home = devkitpro_dir()
    return _program(os.path.join(home, folder, "bin"), name) if home else None


def switch_tool(name):
    return toolkit_program(name) or shutil.which(name) or devkit_program("tools", name)


def hacbrewpack():
    path = os.environ.get("O2N_HACBREWPACK") or core.repo_path("external", "bin", "hacbrewpack")
    path = _program(*os.path.split(path)) or which_any("hacbrewpack")
    # .env may name it from the checkout.
    return os.path.abspath(path) if path else ""


# --- the console's keyset ------------------------------------------------------

def keys_path():
    """O2N_KEYS as typed, else ~/.switch/prod.keys."""
    typed = core.profile_mod().user_path(os.environ.get("O2N_KEYS", ""))
    return typed or os.path.expanduser(os.path.join("~", ".switch", "prod.keys"))


def keys_names(path):
    """The names in a keyset, never the values."""
    with open(path, errors="replace") as f:
        return {line.partition("=")[0].strip().lower() for line in f if "=" in line}


# --- ffmpeg -----------------------------------------------------------------

# Programs of Homebrew (both kinds of Mac) and MacPorts. An app started from
# Finder does not have them on its PATH as Terminal does (issue #3).
MAC_TOOL_DIRS = ("/opt/homebrew/bin", "/usr/local/bin", "/opt/local/bin")


def _path_dirs():
    path = os.environ.get("PATH", "")
    return path.split(os.pathsep) if path else []


def bundled_ffmpeg():
    """The toolkit's own ffmpeg folder (Windows), if both programs are in it."""
    folder = core.repo_path("external", "bin", "ffmpeg")
    end = ".exe" if os.name == "nt" else ""
    both = all(os.path.isfile(os.path.join(folder, name + end)) for name in ("ffmpeg", "ffprobe"))
    return folder if both else None


def use_bundled_ffmpeg():
    """Sets the PATH so this process and the movie tool, which starts ffmpeg by
    name, find the right one: the toolkit's first, then the user's own PATH,
    then the Mac folders above."""
    before = dirs = _path_dirs()
    if sys.platform == "darwin":
        dirs = dirs + [d for d in MAC_TOOL_DIRS if d not in dirs and os.path.isdir(d)]
    own = bundled_ffmpeg()
    if own and own not in dirs:
        dirs = [own] + dirs
    if dirs != before:
        os.environ["PATH"] = os.pathsep.join(dirs)
    return own


def ffmpeg_check():
    """(path, None) of an ffmpeg that writes VP9 and has ffprobe with it, or
    (None, what is wrong)."""
    use_bundled_ffmpeg()
    ffmpeg = which_any("ffmpeg")
    if not ffmpeg:
        return None, "not found"
    if not which_any("ffprobe"):
        return None, "ffprobe not found"
    try:
        encoders = core.captured([ffmpeg, "-hide_banner", "-encoders"], timeout=20).stdout
    except (OSError, subprocess.SubprocessError) as e:
        return None, "%s does not start (%s)" % (ffmpeg, e)
    if "libvpx-vp9" in encoders:
        return ffmpeg, None
    return None, "%s cannot write VP9 (it has no libvpx-vp9)" % ffmpeg


# --- the Python of the shader extractor and of zstd ---------------------------

SHADER_VENV = ("external", "shader-venv")
_ZSTD = "try:\n    from compression import zstd\nexcept ImportError:\n    from backports import zstd\n"
SHADER_IMPORTS = "import lz4.block\n" + _ZSTD  # what o2n_shextract.py needs


def _imports_here(code):
    try:
        exec(compile(code, "probe", "exec"), {})
    except Exception:
        return False
    return True


def venv_python(venv):
    if os.name != "nt":
        return os.path.join(venv, "bin", "python3")
    usual = os.path.join(venv, "Scripts", "python.exe")  # MSYS2 makes bin/ instead
    others = [os.path.join(venv, "bin", name) for name in ("python.exe", "python3.exe")]
    return next(filter(os.path.isfile, [usual] + others), usual)


def shader_python():
    """The one named in O2N_SHADER_PYTHON (tests), the one setup-python made,
    or this one if it has the packages (the AppImage's has). None of them: the
    place where setup-python would put it."""
    named = os.environ.get("O2N_SHADER_PYTHON")
    if named:
        return named
    made = venv_python(core.repo_path(*SHADER_VENV))
    if not os.path.isfile(made) and _imports_here(SHADER_IMPORTS):
        return sys.executable
    return made


def shader_python_problem(python):
    """(good, what to show) for the extractor's Python."""
    if not os.path.isfile(python):
        return False, "not set up yet"
    try:
        tried = core.captured(core.python_argv(python, "-c", SHADER_IMPORTS), timeout=60)
    except (OSError, subprocess.SubprocessError) as e:
        return False, "%s does not start (%s)" % (python, e)
    if tried.returncode == 0:
        return True, python
    said = tried.stderr.strip().splitlines() or ["no output"]
    return False, "%s lacks its packages (%s)" % (python, said[-1])


def zstd_python():
    """A Python that reads zstd (this one from 3.14 on, else the extractor's),
    or None."""
    if _imports_here(_ZSTD):
        return sys.executable
    other = shader_python()
    if other == sys.executable or not os.path.isfile(other):
        return None
    try:
        tried = core.captured(core.python_argv(other, "-c", _ZSTD), timeout=60,
                              stdin=subprocess.DEVNULL)
    except (OSError, subprocess.SubprocessError):
        return None
    return None if tried.returncode else other


def translator_has_runtime():
    """The prebuilt shader translator brings .NET with it, or needs none."""
    if not core.shbuild_mod().xlate_path(core.REPO).endswith(".dll"):
        return True
    folder = core.repo_path("external", "xlate")
    return any(os.path.isfile(os.path.join(folder, lib))
               for lib in ("libcoreclr.so", "libcoreclr.dylib", "coreclr.dll"))


def cmd_setup_python(_args):
    """Makes the extractor's Python: a venv with tools/shaders/requirements.txt.
    A venv knows its own path, so it is made in its final place, and the one
    before comes back if that fails."""
    venv = core.repo_path(*SHADER_VENV)
    wanted = core.repo_path("tools", "shaders", "requirements.txt")
    if not os.path.isfile(wanted):
        raise core.Failure("no_requirements", "%s is missing." % wanted)
    aside = venv + ".old"
    if os.path.isdir(aside):  # an earlier run was cut off: the one put aside is whole, the other may not be
        shutil.rmtree(venv, ignore_errors=True)
        os.replace(aside, venv)
    if os.path.isdir(venv):
        os.replace(venv, aside)
    try:
        _setup_step("venv", [sys.executable, "-X", "utf8", "-m", "venv", venv],
                    "Install your system's venv package (python3-venv on Debian and Ubuntu).")
        python = venv_python(venv)
        _setup_step("pip", [python, "-X", "utf8", "-m", "pip", "install",
                            "--disable-pip-version-check", "--no-input", "-r", wanted],
                    "Check the network: pip downloads the packages.")
    except BaseException:
        shutil.rmtree(venv, ignore_errors=True)
        if os.path.isdir(aside):
            os.replace(aside, venv)
        raise
    shutil.rmtree(aside, ignore_errors=True)
    return {"python": python}


def _setup_step(name, argv, fix):
    shown = (os.path.basename(a) if os.path.isabs(a) else a for a in argv)
    core.emit("log", level="info", text="%s: %s" % (name, " ".join(shown)))
    ran = core.captured(argv, stdin=subprocess.DEVNULL, cwd=core.REPO)
    said = [line for line in (ran.stdout + ran.stderr).splitlines() if line.strip()]
    for line in said:
        core.say(line)
    if ran.returncode:
        # pip's own reason stands above its closing drawing and its notices.
        reasons = [line.strip() for line in said if line.strip().startswith("ERROR: ")]
        why = reasons[-1][7:] if reasons else said[-1] if said else "exit %d" % ran.returncode
        if "Failed building wheel" in why:
            fix = ("That package has nothing ready for Python %d.%d, and this PC cannot build it. "
                   "Install Python 3.12 and set its path under Setup." % sys.version_info[:2])
        raise core.Failure("setup_failed", core.redact("%s failed: %s" % (name, why)), fix)
