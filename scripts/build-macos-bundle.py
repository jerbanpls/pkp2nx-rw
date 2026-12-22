#!/usr/bin/env python3
"""Package the Apple silicon macOS PKP2NX.app bundle, its Python, and the toolkit."""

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

ROOT = Path(__file__).resolve().parents[1]
PY_RELEASE = "20261026"
PY_NAME = "cpython-3.12.16+" + PY_RELEASE
PY_FILE = PY_NAME + "-aarch64-apple-darwin-install_only_stripped.tar.gz"
PY_SHA256 = "353d5f1b4fd2715e7053f12f068435d5bbad16b91e057006b5d01e0925709a7e"
PY_URL = ("https://github.com/astral-sh/python-build-standalone/releases/download/"
          + PY_RELEASE + "/" + PY_FILE.replace("+", "%2B"))
TOOLKIT = "pkp2nx-toolkit-macos-arm64.zip"
BUNDLE = "PKP2NX-macos-arm64.zip"
JIT_ENTITLEMENTS = """<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>com.apple.security.cs.allow-jit</key>
    <true/>
    <key>com.apple.security.cs.allow-unsigned-executable-memory</key>
    <true/>
</dict>
</plist>
"""


def sha256(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def git(*args):
    return subprocess.check_output(["git", "-C", ROOT, *args], encoding="utf-8").strip()


def app_version():
    text = (ROOT / "include/o2n/version.h").read_text(encoding="utf-8")
    m = re.search(r'O2N_VERSION\s+"([^"]+)"', text)
    ver = m.group(1) if m else "1.0"
    digits = re.sub(r"[^0-9.]", "", ver).strip(".")
    return digits or "1.0", ver


def is_macho(path):
    if not path.is_file() or path.is_symlink():
        return False
    try:
        with path.open("rb") as f:
            magic = f.read(4)
        return magic in (b"\xfe\xed\xfa\xcf", b"\xcf\xfa\xed\xfe",
                         b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca")
    except OSError:
        return False


def check_macho_tree(tree):
    bad = []
    count = 0
    for p in sorted(tree.rglob("*")):
        if not is_macho(p):
            continue
        count += 1
        r = subprocess.run(["otool", "-L", str(p)], capture_output=True, text=True, check=True)
        for line in r.stdout.splitlines()[1:]:
            dep = line.strip().split(" (", 1)[0]
            if dep.startswith(("/opt/homebrew/", "/usr/local/")):
                bad.append(f"{p.relative_to(tree)} links {dep}")
    if bad:
        raise ValueError("Mach-O dependencies escape system paths:\n  " + "\n  ".join(bad))
    return count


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
    excluded = ("python/lib/tcl", "python/lib/tk", "python/lib/itcl", "python/lib/thread",
                "python/lib/libtcl", "python/lib/libtk",
                "python/lib/python3.12/tkinter", "python/lib/python3.12/idlelib",
                "python/lib/python3.12/turtledemo", "python/lib/python3.12/turtle.py",
                "python/bin/idle3", "python/bin/idle3.12",
                "python/lib/python3.12/lib-dynload/_dbm",
                "python/lib/python3.12/lib-dynload/_tkinter")
    with tarfile.open(cache, "r:gz") as archive:
        entries = (m for m in archive if "__pycache__" not in m.name.split("/")
                   and not any(m.name == p or m.name.startswith(p + "/") or m.name.startswith(p)
                               for p in excluded))
        kw = {"filter": "data"} if "filter" in tarfile.TarFile.extractall.__code__.co_varnames else {}
        archive.extractall(payload, members=entries, **kw)
    python = payload / "python"
    exe = python / "bin" / "python3"
    subprocess.run([exe, "-I", "-B", "-m", "pip", "install", "--no-cache-dir",
                    "--disable-pip-version-check", "--no-compile", "--only-binary=:all:",
                    "-r", ROOT / "tools/shaders/requirements.txt"], check=True)
    subprocess.run([exe, "-I", "-B", "-c", "import lz4.block; from backports import zstd"],
                   check=True)
    for cache_dir in python.rglob("__pycache__"):
        if cache_dir.is_dir():
            shutil.rmtree(cache_dir)
    return python


def make_icns(png_src, icns_dst):
    if not png_src.is_file() or not shutil.which("sips") or not shutil.which("iconutil"):
        return False
    with tempfile.TemporaryDirectory(prefix="o2n-icon-") as work:
        iconset = Path(work) / "pkp2nx.iconset"
        iconset.mkdir()
        for px in (16, 32, 128, 256, 512):
            subprocess.run(["sips", "-z", str(px), str(px), str(png_src),
                            "--out", str(iconset / f"icon_{px}x{px}.png")],
                           check=True, capture_output=True)
            if px <= 256:
                subprocess.run(["sips", "-z", str(px * 2), str(px * 2), str(png_src),
                                "--out", str(iconset / f"icon_{px}x{px}@2x.png")],
                               check=True, capture_output=True)
        subprocess.run(["iconutil", "-c", "icns", str(iconset), "-o", str(icns_dst)],
                       check=True, capture_output=True)
    return icns_dst.is_file()


def sign_bundle(app_bundle):
    with tempfile.NamedTemporaryFile("w", suffix=".plist", delete=False) as tf:
        tf.write(JIT_ENTITLEMENTS)
        ent = Path(tf.name)
    try:
        # Sign nested Mach-Os inside-out first, then the outer .app bundle.
        res_dir = app_bundle / "Contents/Resources"
        for p in sorted(res_dir.rglob("*")):
            if is_macho(p):
                args = ["codesign", "--force", "--timestamp=none", "--sign", "-"]
                if p.name == "o2n_xlate":
                    args += ["--entitlements", str(ent)]
                args.append(str(p))
                subprocess.run(args, check=True)
        subprocess.run(["codesign", "--force", "--deep", "--timestamp=none", "--sign", "-", str(app_bundle)], check=True)
        subprocess.run(["codesign", "--verify", "--deep", "--strict", str(app_bundle)], check=True)
    finally:
        ent.unlink(missing_ok=True)


def build(toolkit_dir, out, source_tree=None):
    commit = git("rev-parse", "HEAD")
    repo = os.environ.get("O2N_MACOS_REPO") or os.environ.get("GITHUB_REPOSITORY")
    if not repo:
        remote = git("remote", "get-url", "origin")
        repo = re.sub(r".*github\.com[:/]", "", remote).removesuffix(".git")
    if not re.fullmatch(r"[\w.-]+/[\w.-]+", repo, re.ASCII):
        raise ValueError("set O2N_MACOS_REPO to the GitHub owner/repo")
    owner, name = repo.split("/")
    ref = os.environ.get("O2N_MACOS_REF") or os.environ.get("GITHUB_REF_NAME") or commit
    if source_tree:
        if not re.fullmatch("[0-9a-f]{40}", source_tree) or git("cat-file", "-t", source_tree) != "tree":
            raise ValueError("--source-tree requires a Git tree ID")
        base_commit = commit
        commit = source_tree
    elif git("status", "--porcelain", "--untracked-files=no"):
        print(f"build-macos-bundle: source.zip contains commit {commit[:12]}", file=sys.stderr)

    tk = toolkit_dir / TOOLKIT
    with zipfile.ZipFile(tk) as archive:
        manifest = json.loads(archive.read("manifest.json"))
    if (manifest.get("commit"), manifest.get("os"), manifest.get("arch")) != (
            commit, "macos", "arm64"):
        raise ValueError(f"{TOOLKIT} must be built for macOS arm64 at commit {commit[:12]}")
    source_name = manifest["sources"]["hacbrewpack"]["source"]
    if not re.fullmatch(r"hacbrewpack-source-[a-f0-9]{12}\.zip", source_name):
        raise ValueError("the toolkit manifest has an invalid hacBrewPack source filename")
    source = toolkit_dir / source_name
    sums = {n: digest for digest, n in
            (line.split(maxsplit=1) for line in
             (toolkit_dir / "SHA256SUMS").read_text(encoding="utf-8").splitlines() if line)}
    for path in (tk, source):
        if sha256(path) != sums.get(path.name):
            raise ValueError(f"{path.name} does not match the toolkit's SHA256SUMS")

    gui = ROOT / "build/gui"
    exe = gui / "pkp2nx-gui"
    if not exe.is_file():
        raise ValueError("build/gui/pkp2nx-gui is missing (run ./scripts/build-gui.sh)")

    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="o2n-mac-bundle-") as work:
        root = Path(work)
        app_bundle = root / "PKP2NX.app"
        contents = app_bundle / "Contents"
        macos_dir = contents / "MacOS"
        res_dir = contents / "Resources"
        payload = res_dir / "share/ounce2nx/payload"
        macos_dir.mkdir(parents=True)
        payload.mkdir(parents=True)

        shutil.copy2(exe, macos_dir / "pkp2nx-gui")
        os.chmod(macos_dir / "pkp2nx-gui", 0o755)
        shutil.copytree(gui / "resources", res_dir / "resources", ignore=shutil.ignore_patterns("licenses"))
        (res_dir / "engine").mkdir()
        # All of its modules: o2n_engine.py imports the engine_*.py beside it.
        for script in (*sorted((ROOT / "tools/engine").glob("*.py")), ROOT / "tools/engine/apply-update.sh"):
            shutil.copy2(script, res_dir / "engine" / script.name)

        python = bundle_python(payload)
        subprocess.run([sys.executable, "-I", ROOT / "scripts/collect-licenses.py",
                        "gui", "tools", "bundled-sdl2", "macos-switch-tools", "macos-bundle",
                        "--python-dir", python,
                        "--out", res_dir / "resources/licenses"], check=True)

        git("archive", "--format=zip", f"--prefix={name}-{commit}/",
            "-o", str(payload / "source.zip"), commit)
        if source_tree:
            with zipfile.ZipFile(payload / "source.zip", "a") as archive:
                archive.comment = source_tree.encode("ascii")
        shutil.copy2(tk, payload / tk.name)
        shutil.copyfile(source, payload / source.name)
        doc = {"owner": owner, "repo": name, "ref": ref, "commit": commit,
               "python": PY_NAME + "-macos-arm64"}
        if source_tree:
            doc.update(source_tree=source_tree, base_commit=base_commit)
        for key, filename in (("source", "source.zip"), ("toolkit", tk.name),
                              ("hacbrewpack_source", source.name)):
            doc[key] = filename
            doc[key + "_sha256"] = sha256(payload / filename)
        (payload / "payload.json").write_text(json.dumps(doc, indent=1) + "\n",
                                              encoding="utf-8", newline="\n")

        short_ver, full_ver = app_version()
        icon_entry = ""
        if make_icns(ROOT / "src/settings/res/img/o2n_icon.png", res_dir / "pkp2nx.icns"):
            icon_entry = "    <key>CFBundleIconFile</key>\n    <string>pkp2nx</string>\n"
        (contents / "Info.plist").write_text(
            '<?xml version="1.0" encoding="UTF-8"?>\n'
            '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" '
            '"http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n'
            '<plist version="1.0">\n'
            '<dict>\n'
            '    <key>CFBundleName</key>\n'
            '    <string>PKP2NX</string>\n'
            '    <key>CFBundleDisplayName</key>\n'
            '    <string>PKP2NX</string>\n'
            '    <key>CFBundleIdentifier</key>\n'
            '    <string>org.pkp2nx.desktop</string>\n'
            '    <key>CFBundleExecutable</key>\n'
            '    <string>pkp2nx-gui</string>\n'
            '    <key>CFBundlePackageType</key>\n'
            '    <string>APPL</string>\n'
            f'    <key>CFBundleShortVersionString</key>\n    <string>{short_ver}</string>\n'
            f'    <key>CFBundleVersion</key>\n    <string>{full_ver}</string>\n'
            '    <key>LSMinimumSystemVersion</key>\n'
            '    <string>13.0</string>\n'
            '    <key>NSHighResolutionCapable</key>\n'
            '    <true/>\n'
            + icon_entry +
            '</dict>\n'
            '</plist>\n',
            encoding="utf-8", newline="\n")

        count = check_macho_tree(app_bundle)
        print(f"build-macos-bundle: checked Mach-O imports for {count} app and Python files")
        sign_bundle(app_bundle)

        (root / "README.txt").write_text(
            "Drag PKP2NX.app to Applications (or unzip it in Downloads).\n"
            "Because this build is ad-hoc signed without an Apple Developer ID, run this\n"
            "Terminal command once before opening it:\n"
            "  xattr -cr ~/Downloads/PKP2NX.app\n"
            "(Replace ~/Downloads/PKP2NX.app with /Applications/PKP2NX.app if you moved it.)\n\n"
            "First launch installs the included tools and Python into\n"
            "~/Library/Application Support/Ounce2NX if no usable checkout is configured.\n"
            "macOS USB MTP transfer is not included: copy over Wi-Fi (FTP) or put the SD card in your Mac.\n"
            "For portable mode, create portable.txt beside PKP2NX.app.\n"
            "Licences are in PKP2NX.app/Contents/Resources/resources/licenses.\n",
            encoding="utf-8", newline="\n")

        dest = out / BUNDLE
        archive = out / (BUNDLE + ".tmp")
        archive.unlink(missing_ok=True)
        subprocess.run(["zip", "-rqy", str(archive), "PKP2NX.app", "README.txt"],
                       cwd=root, check=True)
        archive.replace(dest)
    print(f"build-macos-bundle: {dest}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--toolkit", type=Path, default=ROOT / "dist")
    parser.add_argument("--out", type=Path, default=ROOT / "out")
    parser.add_argument("--source-tree", help="local builds only: use the same git write-tree ID as toolkit --commit")
    args = parser.parse_args()
    if sys.platform != "darwin" or platform.machine().lower() not in {"arm64", "aarch64"}:
        parser.error("build on macOS Apple silicon (arm64)")
    try:
        build(args.toolkit.resolve(), args.out.resolve(), args.source_tree)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError, zipfile.BadZipFile) as e:
        sys.exit(f"build-macos-bundle: {e}")


if __name__ == "__main__":
    main()
