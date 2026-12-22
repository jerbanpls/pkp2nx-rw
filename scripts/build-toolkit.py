#!/usr/bin/env python3
"""Packs the prebuilt tools of this checkout for one system, for a GitHub
release: dist/pkp2nx-toolkit-<os>-<arch>.zip and dist/SHA256SUMS. The
desktop app's download helper (tools/engine/o2n_fetch.py) installs it into a
checkout of the same commit. The checkout provides the host Python scripts,
including the RomFS image packer.

usage: scripts/build-toolkit.py [--commit SHA] [--out DIR] [--allow-libs]
       scripts/build-toolkit.py --check FILE...   (validate other binaries)

It holds what a user would otherwise build with devkitPro, meson and the
.NET SDK:

  build/pkp2nx-game.nso, build/PKP2NX.nro      the runtime and the settings app
                                              (make; the same on every system).
                                              A runtime built without
                                              Ounce2NX's uam (its present
                                              upscalers off) is refused
  external/bin/hacbrewpack, npdmtool,         the NSP tools (scripts/
  nacptool                                    build-hacbrewpack.sh, devkitPro's
                                              switch-tools)
  external/bin/o2n-uam                        the shader compiler (make
                                              shader-tools)
  external/bin/o2n-mtp.exe                    Windows USB transfer helper
  external/bin/ffmpeg/                        Windows only: ffmpeg and ffprobe for
                                              the movie step, a pinned prebuilt
                                              (scripts/o2n_ffmpeg_win.py)
  external/xlate/                             the shader translator with the .NET
                                              runtime beside it (O2N_XLATE_SELF_
                                              CONTAINED=1 make shader-tools): it
                                              needs no .NET on the user's system
  build/licenses/                             the licence texts of all of these,
                                              with an index (scripts/collect-
                                              licenses.py)
  manifest.json                              the commit, the system, a SHA-256
                                              per file, the sources of the
                                              third-party binaries

Beside it, dist/hacbrewpack-source-<commit>.zip: the source of the
hacBrewPack the binary was built from (GPL-2.0: it goes into the same
release as the binary): its commit, the Mbed TLS archive it was built
against and scripts/build-hacbrewpack.sh.

The extractor's Python is not in it: a venv holds absolute paths. The app
makes it on the user's machine from tools/shaders/requirements.txt, or
brings its own (the AppImage, scripts/build-appimage.sh).

On Linux every binary may link only the C and C++ runtimes (a plain system
has nothing else), and may need no newer glibc and libstdc++ than Ubuntu
22.04 has (GLIBC_2.35, GLIBCXX_3.4.30; checked with binutils' objdump). So
build a release's tools on such a system, without jemalloc (uam links it
only where it is installed; its output is the same). --allow-libs skips
the host dependency checks, for a local test only. On Windows, PE imports must
be inbox Windows DLLs or DLLs shipped in the same directory.
"""

import argparse
import hashlib
import io
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import time
import zipfile
from pathlib import Path

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import o2n_nso  # noqa: E402

EXE = ".exe" if os.name == "nt" else ""
# Libraries every Linux system has.
PLAIN_LIBS = re.compile(r"^(linux-vdso\.so\.1|linux-gate\.so\.1|ld-linux[-\w.]*\.so\.\d|"
                        r"libc\.so\.6|libm\.so\.6|libstdc\+\+\.so\.6|libgcc_s\.so\.1|"
                        r"libpthread\.so\.0|libdl\.so\.2|librt\.so\.1)$")


def die(msg):
    sys.exit("build-toolkit: " + msg)


def windows_pe():
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import o2n_pe
    return o2n_pe


def system_tag():
    # The same spelling as o2n_fetch.system_tag().
    sys.path.insert(0, os.path.join(ROOT, "tools", "engine"))
    import o2n_fetch
    return o2n_fetch.system_tag()


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def devkitpro_tool(name):
    own = os.path.join(ROOT, "external", "bin", name + EXE)
    if os.path.isfile(own):
        return own
    found = shutil.which(name)
    if found:
        return found
    dkp = os.environ.get("DEVKITPRO") or (r"C:\devkitPro" if os.name == "nt" else "/opt/devkitpro")
    p = os.path.join(dkp, "tools", "bin", name + EXE)
    return p if os.path.isfile(p) else None


def source_switch_tools():
    """Collect the source revision of switch-tools built from source."""
    with open(os.path.join(ROOT, "scripts", "build-switch-tools.sh"), encoding="utf-8") as f:
        script = f.read()
    url = re.search(r"^URL=(\S+)$", script, re.M)
    commit = re.search(r"^COMMIT=([a-f0-9]{40})$", script, re.M)
    if not url or not commit:
        die("scripts/build-switch-tools.sh does not name a URL and commit")
    pinned = commit.group(1)
    for tool in ("npdmtool", "nacptool"):
        stamp_path = os.path.join(ROOT, "external", "bin", tool + EXE + ".commit")
        try:
            with open(stamp_path, encoding="utf-8") as f:
                actual = f.read().strip()
        except OSError:
            actual = ""
        if actual != pinned:
            die("external/bin/%s%s was not built from commit %s (run scripts/build-switch-tools.sh)" %
                (tool, EXE, pinned[:12]))
    checkout = os.path.join(ROOT, "external", "switch-tools-src")
    r = subprocess.run(["git", "-C", checkout, "rev-parse", "HEAD"], capture_output=True, text=True)
    if r.returncode != 0 or r.stdout.strip() != pinned:
        die("external/switch-tools-src is not at commit %s" % pinned[:12])
    return {"url": url.group(1), "commit": pinned, "license": "ISC"}


def pinned_hacbrewpack():
    """(url, commit, Mbed TLS version) that scripts/build-hacbrewpack.sh builds."""
    with open(os.path.join(ROOT, "scripts", "build-hacbrewpack.sh"), encoding="utf-8") as f:
        text = f.read()
    url = re.search(r"^HBP_URL=(\S+)$", text, re.M)
    commit = re.search(r"^HBP_COMMIT=([0-9a-f]{40})$", text, re.M)
    mbed = re.search(r"^MBED_VERSION=([0-9.]+)$", text, re.M)
    if not url or not commit or not mbed:
        die("scripts/build-hacbrewpack.sh names no HBP_URL, HBP_COMMIT and MBED_VERSION")
    return url.group(1), commit.group(1), mbed.group(1)


HBP_SOURCE_README = """The source of the hacBrewPack in the Ounce2NX toolkit (GPL-2.0).

  hacBrewPack-{commit12}/      hacBrewPack at commit {commit} of
                              {url}, without src/mbedtls/
                              (its copy of Mbed TLS 2.6.1, which is not
                              built)
  mbedtls-{mbed}.tar.gz      Mbed TLS {mbed}, the official release archive
                              (Apache-2.0 OR GPL-2.0-or-later)
  hacbrewpack-local-comm-id.patch
                              the one change applied to that commit before
                              it is built (git apply): the NACP step keeps a
                              LocalCommunicationId slot already filled
  build-hacbrewpack.sh        how the binary was built from these: the
                              patch, the settings it turns on in Mbed TLS's
                              config.h, and the make calls
"""


HBP_PATCH = "hacbrewpack-local-comm-id.patch"  # in scripts/, applied by build-hacbrewpack.sh


def hacbrewpack_source(out):
    """Writes the source of the hacBrewPack the toolkit holds; its record."""
    url, commit, mbed = pinned_hacbrewpack()
    bin_dir = os.path.join(ROOT, "external", "bin")

    def stamp(ext):
        try:
            with open(os.path.join(bin_dir, "hacbrewpack" + EXE + ext), encoding="utf-8") as f:
                return f.read().strip()
        except OSError:
            return ""
    patch = Path(ROOT, "scripts", HBP_PATCH).read_bytes()
    if stamp(".commit") != commit or stamp(".mbedtls") != mbed \
            or stamp(".patch") != hashlib.sha256(patch).hexdigest():
        die("external/bin/hacbrewpack was not built from commit %s with Mbed TLS %s and "
            "scripts/%s (run scripts/build-hacbrewpack.sh)" % (commit[:12], mbed, HBP_PATCH))
    src = os.path.join(ROOT, "external", "hacBrewPack-src")
    r = subprocess.run(["git", "-C", src, "rev-parse", "HEAD"], capture_output=True, text=True)
    if r.stdout.strip() != commit:
        die("external/hacBrewPack-src is not at commit %s" % commit[:12])
    tar = os.path.join(ROOT, "external", "mbedtls-%s.tar.gz" % mbed)
    if not os.path.isfile(tar):
        die("%s is missing (run scripts/build-hacbrewpack.sh)" % os.path.relpath(tar, ROOT))
    name = "hacbrewpack-source-%s.zip" % commit[:12]
    path = os.path.join(out, name)
    r = subprocess.run(["git", "-C", src, "archive", "--format=tar",
                        "--prefix=hacBrewPack-%s/" % commit[:12], commit,
                        "--", ".", ":(exclude)src/mbedtls"], capture_output=True)
    if r.returncode != 0:
        die("git archive of hacBrewPack failed: %s" % r.stderr.decode("utf-8", "replace").strip())
    stamp = subprocess.check_output(["git", "-C", src, "log", "-1", "--format=%ct", commit])
    when = time.gmtime(int(stamp))[:6]
    readme = HBP_SOURCE_README.format(commit=commit, commit12=commit[:12], url=url, mbed=mbed)
    # Use Git's blob bytes, UTC timestamps and stored entries so Windows and
    # Linux produce the same archive across Git and zlib builds.
    with tarfile.open(fileobj=io.BytesIO(r.stdout)) as source, \
            zipfile.ZipFile(path + ".tmp", "w") as z:
        def add(name, data, mode=0o644):
            zi = zipfile.ZipInfo(name, when)
            zi.create_system = 3
            zi.external_attr = (0o100000 | mode) << 16
            z.writestr(zi, data)

        for member in source:
            if member.isfile():
                with source.extractfile(member) as f:
                    add(member.name, f.read(), member.mode & 0o777)
            elif not member.isdir():
                die("unexpected hacBrewPack source entry: %s" % member.name)
        add("README.txt", readme.encode("utf-8"))
        add(HBP_PATCH, patch)
        add("build-hacbrewpack.sh", Path(ROOT, "scripts", "build-hacbrewpack.sh").read_bytes())
        add(os.path.basename(tar), Path(tar).read_bytes())
    os.replace(path + ".tmp", path)
    return name, {"url": url, "commit": commit, "license": "GPL-2.0", "source": name,
                  "mbedtls": mbed, "patch": HBP_PATCH}


def collect(switch_build, osn):
    """[(path in the toolkit, file on disk)]."""
    out = []

    def need(rel, src, how):
        if not src or not os.path.isfile(src):
            die("%s is missing (%s)" % (rel, how))
        out.append((rel, src))

    need("build/pkp2nx-game.nso", os.path.join(switch_build, "pkp2nx-game.nso"), "make")
    try:
        stock = o2n_nso.built_with_stock_uam(out[-1][1])
    except (OSError, ValueError) as e:
        die("build/pkp2nx-game.nso cannot be read (%s)" % e)
    if stock:
        die("build/pkp2nx-game.nso was built without Ounce2NX's uam, so its present upscalers are "
            "off: build external/bin/o2n-uam (scripts/build-shader-tools.sh --uam-only), then "
            "make clean and make")
    need("build/PKP2NX.nro", os.path.join(switch_build, "PKP2NX.nro"), "make app")
    need("build/PKP2NX-Rescue.nro", os.path.join(switch_build, "PKP2NX-Rescue.nro"), "make app")
    sys.path.insert(0, os.path.join(ROOT, "scripts"))
    import o2n_payload
    o2n_payload.verify(Path(switch_build))
    need("build/switch-files.json", os.path.join(switch_build, "switch-files.json"), "make app")
    need("external/bin/o2n-lsfg-verify" + EXE, os.path.join(ROOT, "external", "bin", "o2n-lsfg-verify" + EXE),
         "scripts/build-lsfg-verify.sh")
    need("external/bin/hacbrewpack" + EXE,
         os.path.join(ROOT, "external", "bin", "hacbrewpack" + EXE), "scripts/build-hacbrewpack.sh")
    for t in ("npdmtool", "nacptool"):
        if osn in ("windows", "macos"):
            need("external/bin/" + t + EXE, os.path.join(ROOT, "external", "bin", t + EXE),
                 "scripts/build-switch-tools.sh")
        else:
            need("external/bin/" + t, devkitpro_tool(t), "devkitPro's switch-tools")
    if osn == "windows":
        rel = "external/bin/o2n-mtp.exe"
        need(rel, os.path.join(ROOT, rel), "scripts/build-mtp.sh")
        # ffmpeg for the movie step (scripts/o2n_ffmpeg_win.py): pinned, unmodified.
        import o2n_ffmpeg_win
        try:
            archive = o2n_ffmpeg_win.fetch(os.path.join(ROOT, "external"))
            out.extend(o2n_ffmpeg_win.extract(archive, os.path.join(ROOT, "build", "toolkit-ffmpeg")))
        except (OSError, ValueError) as e:
            die("the Windows ffmpeg is missing (%s)" % e)
    need("external/bin/o2n-uam" + EXE, os.path.join(ROOT, "external", "bin", "o2n-uam" + EXE),
         "make shader-tools")
    xlate = os.path.join(ROOT, "external", "xlate")
    if not os.path.isfile(os.path.join(xlate, "o2n_xlate.dll")):
        die("external/xlate/o2n_xlate.dll is missing (make shader-tools)")
    runtime = ("coreclr.dll",) if EXE else ("libcoreclr.so", "libcoreclr.dylib")
    if not any(os.path.isfile(os.path.join(xlate, n)) for n in runtime):
        die("external/xlate does not carry the .NET runtime (O2N_XLATE_SELF_CONTAINED=1 "
            "make shader-tools)")
    if EXE and not os.path.isfile(os.path.join(xlate, "o2n_xlate.exe")):
        die("external/xlate/o2n_xlate.exe is missing (make shader-tools)")
    for dirpath, dirs, files in os.walk(xlate):
        dirs.sort()
        for f in sorted(files):
            if f.endswith(".pdb") or f == ".o2n-stamp":
                continue
            src = os.path.join(dirpath, f)
            out.append(("external/xlate/" + os.path.relpath(src, xlate).replace(os.sep, "/"),
                        src))
    return out


# Run as programs, outside external/bin.
EXECUTABLES = ("external/xlate/o2n_xlate", "external/xlate/o2n_xlate.exe")

# The oldest Linux a toolkit is for: Ubuntu 22.04.
OLDEST = {"GLIBC": (2, 35), "GLIBCXX": (3, 4, 30)}


def newest_versions(path):
    """{"GLIBC": (2, 34), ...}: the newest symbol version the ELF needs."""
    r = subprocess.run(["objdump", "-T", path], capture_output=True, text=True)
    if r.returncode != 0:
        die("objdump -T %s failed: %s" % (path, r.stderr.strip()))
    out = {}
    for lib, ver in re.findall(r"\b(GLIBC|GLIBCXX)_(\d+(?:\.\d+)+)\b", r.stdout):
        v = tuple(int(x) for x in ver.split("."))
        out[lib] = max(out.get(lib, v), v)
    return out


def check_libs(files):
    """Linux: each ELF links only PLAIN_LIBS, of versions Ubuntu 22.04 has."""
    if not shutil.which("objdump"):
        die("objdump (binutils) is needed to check the binaries' glibc versions")
    bad = []
    for rel, src in files:
        with open(src, "rb") as f:
            if f.read(4) != b"\x7fELF":
                continue
        r = subprocess.run(["ldd", src], capture_output=True, text=True)
        for line in r.stdout.splitlines():
            lib = line.strip().split(" ", 1)[0]
            # A library beside it goes with it (the .NET runtime's own).
            found = re.search(r"=> (\S+)", line)
            beside = found and os.path.dirname(os.path.abspath(found.group(1))) == \
                os.path.dirname(os.path.abspath(src))
            if lib and not PLAIN_LIBS.match(os.path.basename(lib)) and \
                    "statically" not in line and not beside:
                bad.append("%s links %s" % (rel, lib))
        for lib, v in sorted(newest_versions(src).items()):
            if v > OLDEST[lib]:
                bad.append("%s needs %s_%s (Ubuntu 22.04 has %s_%s)" % (
                    rel, lib, ".".join(map(str, v)), lib, ".".join(map(str, OLDEST[lib]))))
    if bad:
        die("not every Linux system has these:\n  " + "\n  ".join(bad) +
            "\n(build on an older system without them, or --allow-libs for a local test)")


def check_macho_libs(files):
    """macOS: no binary or dylib links /opt/homebrew or /usr/local."""
    if not shutil.which("otool"):
        die("otool is needed to check Mach-O library dependencies on macOS")
    bad = []
    for rel, src in files:
        with open(src, "rb") as f:
            magic = f.read(4)
        if magic not in (b"\xfe\xed\xfa\xcf", b"\xcf\xfa\xed\xfe",
                         b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca"):
            continue
        r = subprocess.run(["otool", "-L", src], capture_output=True, text=True)
        if r.returncode != 0:
            die("otool -L %s failed: %s" % (rel, r.stderr.strip()))
        for line in r.stdout.splitlines()[1:]:
            dep = line.strip().split(" (", 1)[0]
            if dep.startswith(("/opt/homebrew/", "/usr/local/")):
                bad.append("%s links %s" % (rel, dep))
    if bad:
        die("macOS binaries depend on Homebrew or /usr/local libraries:\n  " + "\n  ".join(bad))


def licences(files, osn):
    """Adds build/licenses/: the licence texts of what the toolkit holds,
    with their index (scripts/collect-licenses.py)."""
    tmp = os.path.join(ROOT, "build", "toolkit-licenses")
    shutil.rmtree(tmp, ignore_errors=True)
    parts = ["settings", "runtime", "tools"]
    if osn == "macos":
        parts.append("macos-switch-tools")
    elif osn == "windows":
        parts += ["windows-mingw", "bundled-sdl2", "windows-switch-tools", "windows-mtp",
                  "windows-ffmpeg"]
    r = subprocess.run([sys.executable, "-I", os.path.join(ROOT, "scripts", "collect-licenses.py"),
                        *parts, "--out", tmp])
    if r.returncode:
        die("the licence texts are incomplete (scripts/collect-licenses.py)")
    for dirpath, dirs, names in os.walk(tmp):
        dirs.sort()
        for n in sorted(names):
            src = os.path.join(dirpath, n)
            files.append(("build/licenses/" + os.path.relpath(src, tmp).replace(os.sep, "/"), src))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--commit", help="the checkout's commit (default: git rev-parse HEAD)")
    ap.add_argument("--out", default=os.path.join(ROOT, "dist"))
    ap.add_argument("--switch-build", default=os.path.join(ROOT, "build"), metavar="DIR",
                    help="directory containing pkp2nx-game.nso and PKP2NX.nro")
    ap.add_argument("--allow-libs", action="store_true")
    ap.add_argument("--check", nargs="+", metavar="FILE")
    a = ap.parse_args()
    if a.check:
        osn, _ = system_tag()
        if a.allow_libs:
            print("build-toolkit: dependency checks skipped (--allow-libs)")
        elif osn == "macos":
            check_macho_libs([(f, f) for f in a.check])
            print("build-toolkit: %d Mach-O file(s) link system libraries only" % len(a.check))
        elif EXE:
            pe = windows_pe()
            files = {}
            for f in map(Path, a.check):
                f = f.resolve()
                if f.is_dir():
                    files.update((str(p.as_posix()), p) for _, p in pe.tree_files(f))
                else:
                    files[f.as_posix()] = f
                    files.update((p.as_posix(), p) for p in f.parent.glob("*.dll"))
            try:
                count = pe.validate(files.items())
            except ValueError as e:
                die("Windows PE imports:\n  %s" % e)
            if not count:
                die("no PE files to check")
            print("build-toolkit: Windows PE imports verified for %d files" % count)
        else:
            check_libs([(f, f) for f in a.check])
            print("build-toolkit: %d file(s) run on Ubuntu 22.04 and newer" % len(a.check))
        return
    a.out = os.path.abspath(a.out)  # git -C runs elsewhere
    commit = a.commit
    if not commit:
        r = subprocess.run(["git", "-C", ROOT, "rev-parse", "HEAD"], capture_output=True,
                           text=True)
        commit = r.stdout.strip()
    if not re.fullmatch(r"[0-9a-f]{40}", commit or ""):
        die("no commit (give --commit SHA)")
    osn, arch = system_tag()
    if osn == "windows" and arch != "x86_64":
        die("the Windows toolkit targets x86_64")
    files = collect(a.switch_build, osn)
    sources = {"switch_tools": source_switch_tools()} if osn in ("windows", "macos") else {}
    if osn == "windows":
        import o2n_ffmpeg_win
        sources["ffmpeg"] = o2n_ffmpeg_win.SOURCE
    if osn == "linux" and not a.allow_libs:
        check_libs(files)
    if osn == "macos" and not a.allow_libs:
        check_macho_libs(files)
    if osn == "windows" and not a.allow_libs:
        try:
            pe = windows_pe()
            pe.validate(files)
            pe.validate([(rel, src) for rel, src in files if rel == "external/bin/o2n-mtp.exe"])
        except ValueError as e:
            die("Windows PE imports:\n  %s" % e)
    licences(files, osn)
    os.makedirs(a.out, exist_ok=True)
    hbp_name, hbp = hacbrewpack_source(a.out)
    sources["hacbrewpack"] = hbp
    manifest = {"commit": commit, "os": osn, "arch": arch,
                "built": time.strftime("%Y-%m-%dT%H:%M:%S"),
                "files": {rel: sha256(src) for rel, src in files},
                "sources": sources}
    name = "pkp2nx-toolkit-%s-%s.zip" % (osn, arch)
    path = os.path.join(a.out, name)
    with zipfile.ZipFile(path + ".tmp", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("manifest.json", json.dumps(manifest, indent=1))
        for rel, src in files:
            zi = zipfile.ZipInfo.from_file(src, rel)
            zi.compress_type = zipfile.ZIP_DEFLATED
            mode = 0o755 if rel.startswith("external/bin/") or rel in EXECUTABLES else 0o644
            zi.external_attr = (0o100000 | mode) << 16
            with open(src, "rb") as f:
                z.writestr(zi, f.read())
    os.replace(path + ".tmp", path)
    # SHA256SUMS: this system's line replaces its old one; others stay
    # (each system's job adds its own).
    sums = os.path.join(a.out, "SHA256SUMS")
    lines = {}
    if os.path.isfile(sums):
        for line in open(sums, encoding="utf-8"):
            parts = line.split()
            if len(parts) == 2:
                lines[parts[1]] = parts[0]
    lines[name] = sha256(path)
    lines[hbp_name] = sha256(os.path.join(a.out, hbp_name))
    with open(sums, "w", encoding="utf-8", newline="\n") as f:
        for n in sorted(lines):
            f.write("%s  %s\n" % (lines[n], n))
    print("build-toolkit: %s (%d files, %.1f MiB) for commit %s" % (
        path, len(files), os.path.getsize(path) / 1048576, commit[:12]))


if __name__ == "__main__":
    main()
