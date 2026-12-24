# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""What the Windows zip and the Mac app have in common (build-windows-bundle.py,
build-macos-bundle.py; the AppImage has a script of its own).

Next to the desktop app itself, each carries a folder "payload" that the app
installs for the player at its first start (tools/engine/o2n_fetch.py bundled):

    python/       a Python with the two packages that the scripts need
    source.zip    this repository, at the commit the app is of
    toolkit       the zip of build-toolkit.py, of the same commit
    hacBrewPack   the source of that program, as its licence asks
    payload.json  names those files, with their SHA-256
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(1, str(ROOT / "tools" / "engine"))
from o2n_fetch import file_sha256  # noqa: E402

# python-build-standalone: a Python that runs from any folder.
PYTHON_DAY = "20261026"
PYTHON = "cpython-3.12.16+" + PYTHON_DAY
PYTHON_FROM = "https://github.com/astral-sh/python-build-standalone/releases/download/"


def git(*args):
    done = subprocess.run(["git", "-C", str(ROOT), *args], check=True, stdout=subprocess.PIPE,
                          encoding="utf-8")
    return done.stdout.strip()


class Source:
    """The version that is packed, and the GitHub repository to look for newer ones in.

    With `tree`, for a try on one's own computer, it is a Git tree that was never
    committed (git write-tree; build-toolkit.py takes the same one as --commit)."""

    def __init__(self, system, tree=None):
        def told(what, github):
            return os.environ.get("O2N_%s_%s" % (system.upper(), what)) or os.environ.get(github)

        self.head = git("rev-parse", "HEAD")
        self.tree = tree
        self.commit = tree or self.head
        if tree and not (re.fullmatch("[0-9a-f]{40}", tree) and git("cat-file", "-t", tree) == "tree"):
            raise ValueError("--source-tree requires a Git tree ID")
        where = told("REPO", "GITHUB_REPOSITORY")
        if not where:
            where = re.split(r"github\.com[:/]", git("remote", "get-url", "origin"))[-1]
            where = where.removesuffix(".git")
        named = re.fullmatch(r"([\w.-]+)/([\w.-]+)", where, re.ASCII)
        if not named:
            raise ValueError("set O2N_%s_REPO to the GitHub owner/repo" % system.upper())
        self.owner, self.repo = named.groups()
        self.ref = told("REF", "GITHUB_REF_NAME") or self.head

    def note(self):
        """A sentence for the one who builds, if this is not simply what lies there."""
        if self.tree:
            return "local source tree %s based on %s" % (self.tree, self.head)
        if git("status", "--porcelain", "--untracked-files=no"):
            return "the tree has changes; source.zip holds commit %s only" % self.commit[:12]
        return None

    def write(self, path):
        git("archive", "--format=zip", "--output=%s" % path,
            "--prefix=%s-%s/" % (self.repo, self.commit), self.commit)
        if self.tree:
            # The installer reads the version from the zip's comment, and git writes
            # one for commits only.
            with zipfile.ZipFile(path, "a") as archive:
                archive.comment = self.tree.encode()

    def about(self):
        about = {"owner": self.owner, "repo": self.repo, "ref": self.ref, "commit": self.commit}
        return dict(about, source_tree=self.tree, base_commit=self.head) if self.tree else about


class Toolkit:
    """The files of build-toolkit.py in `folder`: they have to be of this version, for
    this system, and as they were when SHA256SUMS was written."""

    def __init__(self, folder, system, machine, commit):
        self.zip = folder / ("pkp2nx-toolkit-%s-%s.zip" % (system, machine))
        with zipfile.ZipFile(self.zip) as archive:
            self.manifest = json.loads(archive.read("manifest.json"))
        if [self.manifest.get(k) for k in ("commit", "os", "arch")] != [commit, system, machine]:
            raise ValueError("%s is not for %s %s at commit %s"
                             % (self.zip.name, system, machine, commit[:12]))
        name = self.manifest["sources"]["hacbrewpack"]["source"]
        if not re.fullmatch("hacbrewpack-source-[0-9a-f]{12}[.]zip", name):
            raise ValueError("the toolkit's manifest names no hacBrewPack source")
        self.hacbrewpack = folder / name
        rows = (folder / "SHA256SUMS").read_text(encoding="utf-8").splitlines()
        for file in self.zip, self.hacbrewpack:
            if [file_sha256(file), file.name] not in [row.split(maxsplit=1) for row in rows]:
                raise ValueError("%s is not the file in SHA256SUMS" % file.name)


def python_archive(kind, digest):
    """The pinned Python for `kind` of computer, from external/ or from the internet."""
    name = "%s-%s-install_only_stripped.tar.gz" % (PYTHON, kind)
    kept = ROOT / "external" / name
    if kept.is_file() and file_sha256(kept) == digest:
        return kept
    kept.parent.mkdir(exist_ok=True)
    part = kept.with_name(name + ".part")
    try:
        url = PYTHON_FROM + PYTHON_DAY + "/" + name.replace("+", "%2B")
        with urllib.request.urlopen(url, timeout=60) as answer, open(part, "wb") as out:
            shutil.copyfileobj(answer, out)
        if file_sha256(part) != digest:
            raise ValueError("%s is not the file this script was written for" % name)
        part.replace(kept)
    finally:
        part.unlink(missing_ok=True)
    return kept


def add_python(payload, archive, program, without):
    """Unpacks it as payload/python, without what begins with a name in `without`
    (window toolkits, games, the editor), and installs the scripts' packages."""
    without = tuple("python/" + name for name in without)

    def wanted(entry, folder):
        if entry.name.startswith(without) or "__pycache__" in Path(entry.name).parts:
            return None
        return tarfile.data_filter(entry, folder)

    with tarfile.open(archive) as packed:
        packed.extractall(payload, filter=wanted)
    python = payload / "python"

    def run(*args):
        # -B: compiled files would name this computer's folders, and change the
        # app's files after they were signed.
        subprocess.run([str(python / program), "-I", "-B", *args], check=True)

    run("-m", "pip", "install", "--requirement", str(ROOT / "tools/shaders/requirements.txt"),
        "--only-binary", ":all:", "--no-compile", "--no-cache-dir", "--disable-pip-version-check")
    run("-c", "import lz4.block; from backports import zstd")
    return python


def add_app(program, app, resources, engine, updater):
    """The app, its pictures and texts, and the scripts it starts."""
    app.mkdir(parents=True, exist_ok=True)
    shutil.copy2(program, app)
    # The licence texts are collected for each package: add_licences.
    shutil.copytree(ROOT / "build/gui/resources", resources, ignore=shutil.ignore_patterns("licenses"))
    engine.mkdir()
    for script in [*(ROOT / "tools/engine").glob("*.py"), ROOT / "tools/engine" / updater]:
        shutil.copy2(script, engine)


def add_licences(resources, python, *parts):
    subprocess.run([sys.executable, "-I", str(ROOT / "scripts/collect-licenses.py"), "gui", "tools",
                    *parts, "--python-dir", str(python), "--out", str(resources / "licenses")],
                   check=True)


def add_payload(payload, source, toolkit, system):
    """Everything in the payload but the Python."""
    source.write(payload / "source.zip")
    about = dict(source.about(), python="%s-%s" % (PYTHON, system), source="source.zip")
    for key, file in ("toolkit", toolkit.zip), ("hacbrewpack_source", toolkit.hacbrewpack):
        shutil.copy(file, payload)
        about[key] = file.name
    for key in "source", "toolkit", "hacbrewpack_source":
        about[key + "_sha256"] = file_sha256(payload / about[key])
    write_text(payload / "payload.json", json.dumps(about, indent=1) + "\n")


def write_text(path, text):
    # The same bytes on every system.
    path.write_bytes(text.encode("utf-8"))


def main(name, about, fits, build):
    """The command line. `fits`: None, or what computer is needed instead.
    `build(toolkit folder, out folder, tree)` returns the finished file."""
    parser = argparse.ArgumentParser(description=about)
    parser.add_argument("--toolkit", metavar="DIR", default=ROOT / "dist",
                        help="where build-toolkit.py wrote to (default: dist)")
    parser.add_argument("--out", metavar="DIR", default=ROOT / "out")
    parser.add_argument("--source-tree", metavar="ID",
                        help="for local tries: pack this Git tree instead of the last commit")
    args = parser.parse_args()
    if fits:
        parser.error(fits)
    out = Path(args.out).resolve()
    try:
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="pkp2nx-bundle-") as work:
            made = build(Path(args.toolkit).resolve(), out, args.source_tree, Path(work))
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError, zipfile.BadZipFile) as e:
        sys.exit("%s: %s" % (name, e))
    print("%s: %s" % (name, made))
