#!/usr/bin/env python3
"""Package the Windows desktop app, its Python, and the toolkit for this commit."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import o2n_pe

ROOT = Path(__file__).resolve().parents[1]
PY_RELEASE = "20261026"
PY_NAME = "cpython-3.12.16+" + PY_RELEASE
PY_FILE = PY_NAME + "-x86_64-pc-windows-msvc-install_only_stripped.tar.gz"
PY_SHA256 = "1f2ab53880fc67ea323398c6388e05af28addc99a8e389209f08a51fdff4b149"
PY_URL = ("https://github.com/astral-sh/python-build-standalone/releases/download/"
          + PY_RELEASE + "/" + PY_FILE.replace("+", "%2B"))
TOOLKIT = "pkp2nx-toolkit-windows-x86_64.zip"
BUNDLE = "PKP2NX-windows-x86_64.zip"


def sha256(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def git(*args):
    return subprocess.check_output(["git", "-C", ROOT, *args], encoding="utf-8").strip()


def bundle_python(payload):
    cache = ROOT / "external" / PY_FILE
    cache.parent.mkdir(exist_ok=True)
    if not cache.is_file() or sha256(cache) != PY_SHA256:
        with tempfile.TemporaryDirectory(prefix="o2n-python-", dir=cache.parent) as work:
            download = Path(work) / PY_FILE
            with urllib.request.urlopen(PY_URL, timeout=60) as response, download.open("wb") as dst:
                shutil.copyfileobj(response, dst)
            if sha256(download) != PY_SHA256:
                raise ValueError(f"{PY_FILE} does not match its pinned SHA-256")
            download.replace(cache)
    # Match the AppImage's Python feature set. The pip.exe launchers embed the
    # build path; python.exe -m pip works after relocation.
    excluded = ("python/tcl", "python/Lib/tkinter", "python/Lib/idlelib",
                "python/Lib/turtledemo", "python/Lib/turtle.py", "python/Scripts",
                "python/DLLs/_tkinter.pyd", "python/DLLs/tcl86t.dll", "python/DLLs/tk86t.dll")
    with tarfile.open(cache, "r:gz") as archive:
        entries = (m for m in archive if "__pycache__" not in m.name.split("/")
                   and not any(m.name == p or m.name.startswith(p + "/") for p in excluded))
        archive.extractall(payload, members=entries, filter="data")
    python = payload / "python"
    exe = python / "python.exe"
    subprocess.run([exe, "-I", "-B", "-m", "pip", "install", "--no-cache-dir",
                    "--disable-pip-version-check", "--no-compile", "--only-binary=:all:",
                    "-r", ROOT / "tools/shaders/requirements.txt"], check=True)
    subprocess.run([exe, "-I", "-B", "-c", "import lz4.block; from backports import zstd"],
                   check=True)
    return python


def build(toolkit_dir, out, source_tree=None):
    commit = git("rev-parse", "HEAD")
    repo = os.environ.get("O2N_WINDOWS_REPO") or os.environ.get("GITHUB_REPOSITORY")
    if not repo:
        remote = git("remote", "get-url", "origin")
        repo = re.sub(r".*github\.com[:/]", "", remote).removesuffix(".git")
    if not re.fullmatch(r"[\w.-]+/[\w.-]+", repo, re.ASCII):
        raise ValueError("set O2N_WINDOWS_REPO to the GitHub owner/repo")
    owner, name = repo.split("/")
    ref = os.environ.get("O2N_WINDOWS_REF") or os.environ.get("GITHUB_REF_NAME") or commit
    if source_tree:
        if not re.fullmatch("[0-9a-f]{40}", source_tree) or git("cat-file", "-t", source_tree) != "tree":
            raise ValueError("--source-tree requires a Git tree ID")
        print(f"build-windows-bundle: local source tree {source_tree} based on {commit}")
        # Use a separate checkout for each local snapshot, even at the same HEAD.
        base_commit = commit
        commit = source_tree
    elif git("status", "--porcelain", "--untracked-files=no"):
        print(f"build-windows-bundle: source.zip contains commit {commit[:12]}", file=sys.stderr)

    tk = toolkit_dir / TOOLKIT
    with zipfile.ZipFile(tk) as archive:
        manifest = json.loads(archive.read("manifest.json"))
    if (manifest.get("commit"), manifest.get("os"), manifest.get("arch")) != (
            commit, "windows", "x86_64"):
        raise ValueError(f"{TOOLKIT} must be built for Windows x86_64 at commit {commit[:12]}")
    source_name = manifest["sources"]["hacbrewpack"]["source"]
    if not re.fullmatch(r"hacbrewpack-source-[a-f0-9]{12}\.zip", source_name):
        raise ValueError("the toolkit manifest has an invalid hacBrewPack source filename")
    source = toolkit_dir / source_name
    sums = {name: digest for digest, name in
            (line.split(maxsplit=1) for line in
             (toolkit_dir / "SHA256SUMS").read_text(encoding="utf-8").splitlines() if line)}
    for path in (tk, source):
        if sha256(path) != sums.get(path.name):
            raise ValueError(f"{path.name} does not match the toolkit's SHA256SUMS")
    with zipfile.ZipFile(tk) as archive:
        o2n_pe.validate((entry.filename, zipfile.Path(archive, entry.filename))
                        for entry in archive.infolist() if not entry.is_dir())
        for rel in ("external/bin/o2n-mtp.exe",):
            helper = zipfile.Path(archive, rel)
            if rel not in manifest["files"] or not helper.is_file():
                raise ValueError(f"the Windows toolkit is missing {rel}")
            o2n_pe.validate([(rel, helper)])

    gui = ROOT / "build/gui"
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="o2n-bundle-") as work:
        root = Path(work)
        app = root / "bin"
        payload = root / "share/ounce2nx/payload"
        payload.mkdir(parents=True)
        app.mkdir()
        exe = gui / "pkp2nx-gui.exe"
        if "sdl2.dll" in o2n_pe.imports(exe):
            raise ValueError("build the GUI with O2N_GUI_SYSTEM_SDL2=OFF for the portable bundle")
        shutil.copy2(exe, app / exe.name)
        shutil.copytree(gui / "resources", app / "resources", ignore=shutil.ignore_patterns("licenses"))
        (app / "engine").mkdir()
        # All of its modules: o2n_engine.py imports the engine_*.py beside it.
        for script in (*sorted((ROOT / "tools/engine").glob("*.py")), ROOT / "tools/engine/apply-update.ps1"):
            shutil.copy2(script, app / "engine" / script.name)

        python = bundle_python(payload)
        subprocess.run([sys.executable, "-I", ROOT / "scripts/collect-licenses.py",
                        "gui", "tools", "windows-mingw", "bundled-sdl2", "windows-switch-tools",
                        "windows-mtp", "windows-ffmpeg", "windows-bundle",
                        "--python-dir", python,
                        "--out", app / "resources/licenses"], check=True)
        o2n_pe.validate(o2n_pe.tree_files(root), (python.relative_to(root).as_posix(),))

        git("archive", "--format=zip", f"--prefix={name}-{commit}/",
            "-o", str(payload / "source.zip"), commit)
        if source_tree:
            # git archive only supplies the installer identity for commit objects.
            with zipfile.ZipFile(payload / "source.zip", "a") as archive:
                archive.comment = source_tree.encode("ascii")
        shutil.copy2(tk, payload / tk.name)
        shutil.copyfile(source, payload / source.name)
        doc = {"owner": owner, "repo": name, "ref": ref, "commit": commit,
               "python": PY_NAME + "-win-x64"}
        if source_tree:
            doc.update(source_tree=source_tree, base_commit=base_commit)
        for key, filename in (("source", "source.zip"), ("toolkit", tk.name),
                              ("hacbrewpack_source", source.name)):
            doc[key] = filename
            doc[key + "_sha256"] = sha256(payload / filename)
        (payload / "payload.json").write_text(json.dumps(doc, indent=1) + "\n",
                                              encoding="utf-8", newline="\n")
        (root / "README.txt").write_text(
            "Extract this ZIP and open bin\\pkp2nx-gui.exe.\n"
            "First launch installs the included tools and Python into your user data folder "
            "if no usable checkout is configured.\n"
            "To switch from an existing checkout, open Setup and press Use it at this app's version.\n"
            "For portable mode, create portable.txt next to pkp2nx-gui.exe to keep settings "
            "and data in the data folder beside the executable. O2N_DATA_DIR can set another location.\n"
            "Licences are in bin\\resources\\licenses.\n",
            encoding="utf-8", newline="\n")
        dest = out / BUNDLE
        with tempfile.TemporaryDirectory(prefix=".o2n-zip-", dir=out) as staging:
            archive = Path(staging) / dest.name
            with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
                for path in sorted(root.rglob("*")):
                    if path.is_file():
                        z.write(path, path.relative_to(root).as_posix())
            archive.replace(dest)
    print(f"build-windows-bundle: {dest}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--toolkit", type=Path, default=ROOT / "dist")
    parser.add_argument("--out", type=Path, default=ROOT / "out")
    parser.add_argument("--source-tree", help="local builds only: use the same git write-tree ID as toolkit --commit")
    args = parser.parse_args()
    if os.name != "nt" or platform.machine().lower() not in {"amd64", "x86_64"}:
        parser.error("build on Windows x86_64")
    try:
        build(args.toolkit.resolve(), args.out.resolve(), args.source_tree)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError, zipfile.BadZipFile) as e:
        sys.exit(f"build-windows-bundle: {e}")


if __name__ == "__main__":
    main()
