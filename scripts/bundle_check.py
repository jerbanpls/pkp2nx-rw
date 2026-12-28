# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""What test-windows-bundle.py and test-macos-bundle.py have in common: install a
finished bundle as its first start does, in a home folder of its own and without
the build tools in reach, and use what was installed."""
import argparse
import json
import os
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(1, str(ROOT / "tools" / "engine"))
import o2n_fetch  # noqa: E402

# Settings that could lead a program to a tool of this computer.
OUTSIDE = ("O2N_", "PYTHON", "DOTNET_", "DEVKIT", "MSYS", "HOMEBREW")
APP_LICENCES = """README PKP2NX-GPLv3 Ounce2NX borealis-NOTICE SDL2 IBM-Plex stb portable-file-dialogs
    hacBrewPack mbedtls switch-tools cJSON lz4-library python/LICENSE.cpython
    python/LICENSE.openssl-3""".split()
TOOLKIT_LICENCES = """README PKP2NX-GPLv3 Ounce2NX libnx newlib libvpx-PATENTS hacBrewPack mbedtls
    switch-tools cJSON uam Ryujinx dotnet dotnet-ThirdPartyNotices Monocypher
    lsfg-deko3d-GPLv3 lsfg-uam SPIRV-Cross DXVK-dxbc Vulkan-Headers""".split()
READY = """python runtime settings_app hacbrewpack switch_tools shader_tools shader_python
    dotnet""".split()
SHADER = """#version 460
layout(local_size_x = 8) in;
layout(std430, binding = 0) buffer Numbers { uint number[]; };
void main() { number[gl_GlobalInvocationID.x] += number[gl_GlobalInvocationID.x]; }
"""


class Wrong(Exception):
    """The bundle is not fit to give out; the text says why."""


def need(folder, *names):
    """These files are there, and something is in them."""
    lacking = [name for name in names
               if not (folder / name).is_file() or not (folder / name).stat().st_size]
    if lacking:
        raise Wrong("missing or empty in %s: %s" % (folder, ", ".join(lacking)))


def need_licences(folder, names):
    need(folder, *(name + ".txt" for name in names))


def need_none(folder, *names):
    found = [name for name in names if (folder / name).exists()]
    if found:
        raise Wrong("of another system, in %s: %s" % (folder, ", ".join(found)))


class Room:
    """A folder for the test, with a home folder, and how to start programs in it."""

    def __init__(self, folder, path, **settings):
        self.folder, self.home = folder, folder / "home"
        self.home.mkdir()
        kept = {name: value for name, value in os.environ.items()
                if not name.upper().startswith(OUTSIDE)}
        self.settings = {**kept, "PATH": path, "HOME": str(self.home), **settings}

    def start(self, *command, status=0, inside=None, flags=0):
        """Runs a program to its end, in the folder `inside`; anything but `status` is a failure."""
        done = subprocess.run([str(word) for word in command], cwd=inside or self.folder, env=self.settings,
                              stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, encoding="utf-8", errors="replace", timeout=120,
                              creationflags=flags)
        if done.returncode != status:
            raise Wrong("%s ended with %s, not %s:\n%s%s" % (
                Path(command[0]).name, done.returncode, status, done.stdout, done.stderr))
        return done

    def run(self, *command, status=0, inside=None, flags=0):
        """The same; returns all that it printed."""
        done = self.start(*command, status=status, inside=inside, flags=flags)
        return done.stdout + done.stderr

    def ask(self, python, script, *args):
        """The answer of one of the app's scripts, which print a line of JSON for
        everything they have to say."""
        done = self.start(python, "-I", "-B", "-X", "utf8", script, *args)
        said = [json.loads(line) for line in done.stdout.splitlines()]
        answers = [line["data"] for line in said if line["t"] == "result"]
        if not answers or said[-1]["t"] != "end" or not said[-1].get("ok"):
            raise Wrong("%s %s gave no answer: %s" % (Path(script).name, args[0], said[-1:]))
        return answers[0]


class Installed:
    """The bundle after its first start."""

    def __init__(self, room, payload, python, engine, data):
        need(payload, "payload.json")
        self.room, self.engine = room, engine
        self.about = json.loads((payload / "payload.json").read_text(encoding="utf-8"))
        # The installer compares the files with their SHA-256 in payload.json.
        done = room.ask(python, engine / "o2n_fetch.py", "bundled", payload, data)
        self.checkout, self.python = Path(done["dir"]), Path(done["python"])
        if done["commit"] != self.about["commit"] or done["existing"]:
            raise Wrong("the first start did not install commit %s" % self.about["commit"])
        for path in self.checkout, self.python:
            if data not in path.parents:
                raise Wrong("installed outside of the user's folder: %s" % path)
        self.programs = self.checkout / "external/bin"
        need_licences(self.checkout / "build/licenses", TOOLKIT_LICENCES)
        need(self.checkout, "scripts/o2n_payload.py", "tools/logdrop/logdrop.py",
             "build/PKP2NX-Rescue.nro", "build/switch-files.json")

    def program(self, name):
        path = self.programs / (name + (".exe" if os.name == "nt" else ""))
        need(self.programs, path.name)
        return path

    def checks(self, *more):
        """Setup's list of what is ready ("doctor"), once all that a bundle has to
        bring is on it as ready."""
        script = self.checkout / "tools/engine/o2n_engine.py"
        if self.about.get("source_tree") and \
                script.read_bytes() != (self.engine / script.name).read_bytes():
            raise Wrong("the app and the source it carries are not of the same version")
        self.room.run(self.python, "-I", "-B", "-c", "import lz4.block; from backports import zstd")
        self.room.settings["O2N_SHADER_PYTHON"] = str(self.python)
        answer = self.room.ask(self.python, script, "--repo", self.checkout, "doctor")
        found = {check["id"]: check for check in answer["checks"]}
        wrong = [str(found.get(name, name + " is not on the list")) for name in (*READY, *more)
                 if found.get(name, {}).get("status") != "ok"]
        if wrong:
            raise Wrong("doctor: " + "\n  ".join(wrong))
        if found["dotnet"]["detail"] != "bundled":
            raise Wrong("doctor uses another .NET than the bundle's: %(detail)s" % found["dotnet"])
        return found

    def try_shader_tools(self):
        translator = "o2n_xlate" + (".exe" if os.name == "nt" else "")
        self.room.run(self.checkout / "external/xlate" / translator, "selftest")
        uam = self.program("o2n-uam")
        changes = json.loads((self.checkout / "tools/shaders/uam/changes.json").read_text("utf-8"))
        name = self.room.run(uam, "--o2n-id").strip()
        if name != changes["changes"][-1]["id"]:
            raise Wrong("o2n-uam is version %s, not the last one in changes.json" % name)
        source, made = self.room.folder / "double.comp", self.room.folder / "double.dksh"
        source.write_text(SHADER)
        self.room.run(uam, "-s", "comp", "-o", made, source)
        begins(made, b"DKSH")

    def try_title_tools(self):
        """The programs that make the game's package for the console."""
        usage = self.room.run(self.program("hacbrewpack"), "--help", status=1)
        if not ("hacBrewPack v" in usage and "Usage:" in usage):
            raise Wrong("hacBrewPack does not print its help")
        rights, title = self.room.folder / "main.npdm", self.room.folder / "control.nacp"
        self.room.run(self.program("npdmtool"), self.checkout / "config/game.npdm.json", rights)
        begins(rights, b"META")
        self.room.run(self.program("nacptool"), "--create", "Bundle test", "PKP2NX", "1.0", title)
        begins(title, b"Bundle test\0")
        if title.stat().st_size != 0x4000:
            raise Wrong("nacptool made %d bytes" % title.stat().st_size)

    def try_lsfg_tools(self):
        """The programs for frame generation, without a DLL: they start and say what is wrong."""
        nothing = self.room.folder / "nothing"
        self.room.run(self.program("o2n-lsfg-verify"), nothing, status=1)
        said = self.room.run(self.program("o2n-lsfg-prep"), "--dll", nothing, "--out",
                             self.room.folder / "made", status=1)
        if "cannot read the DLL" not in said:
            raise Wrong("o2n-lsfg-prep does not say that it cannot read the DLL: " + said)


def begins(path, start):
    data = path.read_bytes()
    if not data.startswith(start):
        raise Wrong("%s begins with %r, not %r" % (path.name, data[:16], start))


def main(name, about, fits, test):
    """The command line. `test(archive, folder)` uses that empty folder."""
    parser = argparse.ArgumentParser(description=about)
    parser.add_argument("archive", help="the finished bundle")
    archive = Path(parser.parse_args().archive).resolve()
    if fits:
        parser.error(fits)
    try:
        # A space in the path: many user folders have one.
        with tempfile.TemporaryDirectory(prefix="pkp2nx test ") as folder:
            test(archive, Path(folder).resolve())
    except (Wrong, OSError, ValueError, LookupError, subprocess.SubprocessError,
            zipfile.BadZipFile, o2n_fetch.Failure) as e:
        sys.exit("%s: %s: %s" % (name, type(e).__name__, e))
    print("%s: %s installs and its programs run" % (name, archive.name))
