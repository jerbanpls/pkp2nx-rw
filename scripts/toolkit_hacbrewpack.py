# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The source of our hacBrewPack, for build-toolkit.py.

hacBrewPack is under the GPL-2.0: whoever gets the program must be able to
get what it was built from. scripts/build-hacbrewpack.sh builds it and notes
beside the program which commit, which Mbed TLS and which patch it used. Here
those notes are compared with what the script says now, and the same things go
into hacbrewpack-source-<commit>.zip. Errors are ValueErrors.
"""
import hashlib
import io
import os
import re
import subprocess
import tarfile
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXTERNAL = ROOT / "external"
CHECKOUT = EXTERNAL / "hacBrewPack-src"
BUILDER = ROOT / "scripts" / "build-hacbrewpack.sh"
PATCH = ROOT / "scripts" / "hacbrewpack-local-comm-id.patch"
UTF8 = [ROOT / "tools" / "lsfg" / name for name in ("utf8.rc", "utf8.manifest")]

README = """\
What the hacBrewPack in the PKP2NX toolkit is built from (GPL-2.0).

hacBrewPack-{short}/
    hacBrewPack, commit {commit} of
    {url}
    Without src/mbedtls/: that Mbed TLS 2.6.1 is not used.
mbedtls-{mbedtls}.tar.gz
    Mbed TLS {mbedtls} as its authors released it (Apache-2.0 OR
    GPL-2.0-or-later). This one is built in.
hacbrewpack-local-comm-id.patch
    Our one change to hacBrewPack (git apply): a LocalCommunicationId that is
    already in the NACP is left there.
build-hacbrewpack.sh
    How to build it from the above: applies the patch, turns on what is needed
    in Mbed TLS's config.h, and calls make.
utf8.rc, utf8.manifest
    Only for Windows (tools/lsfg/ for the script): file names are UTF-8.
"""


def pinned():
    """{"url", "commit", "mbedtls"}: what the build script builds."""
    script = BUILDER.read_text(encoding="utf-8")
    found = {}
    for key, variable, form in (("url", "HBP_URL", r"\S+"), ("commit", "HBP_COMMIT", "[0-9a-f]{40}"),
                                ("mbedtls", "MBED_VERSION", "[0-9.]+")):
        line = re.search("^%s=(%s)$" % (variable, form), script, re.M)
        if not line:
            raise ValueError("scripts/build-hacbrewpack.sh names no HBP_URL, HBP_COMMIT and MBED_VERSION")
        found[key] = line.group(1)
    return found


def _git(*args):
    done = subprocess.run(["git", "-C", str(CHECKOUT), *args], capture_output=True)
    if done.returncode:
        raise ValueError("git %s of hacBrewPack failed: %s"
                         % (args[0], done.stderr.decode("utf-8", "replace").strip()))
    return done.stdout


def _check_program(source, patch):
    """The program in external/bin must be made of exactly this source."""
    program = str(EXTERNAL / "bin" / ("hacbrewpack.exe" if os.name == "nt" else "hacbrewpack"))
    wanted = {".commit": source["commit"], ".mbedtls": source["mbedtls"],
              ".patch": hashlib.sha256(patch).hexdigest()}
    for note, value in wanted.items():
        path = Path(program + note)
        if not path.is_file() or path.read_text(encoding="utf-8").strip() != value:
            raise ValueError(
                "external/bin/hacbrewpack was not built from commit %s with Mbed TLS %s and "
                "scripts/%s (run scripts/build-hacbrewpack.sh)"
                % (source["commit"][:12], source["mbedtls"], PATCH.name))


def _checked_out():
    try:
        return _git("rev-parse", "HEAD").decode().strip()
    except (OSError, ValueError):
        return ""


def _committed_files(commit, folder):
    """(name in the zip, content, mode) of the commit, without its Mbed TLS.
    From git's own store: a checkout on Windows can have other line ends."""
    data = _git("archive", "--format=tar", "--prefix=%s/" % folder, commit,
                "--", ".", ":(exclude)src/mbedtls")
    with tarfile.open(fileobj=io.BytesIO(data)) as tar:
        for entry in tar:
            if entry.isfile():
                yield entry.name, tar.extractfile(entry).read(), entry.mode & 0o777
            elif not entry.isdir():
                raise ValueError("unexpected hacBrewPack source entry: %s" % entry.name)


def write_source(out):
    """Writes the zip into the folder `out`; returns (its name, its entry for
    the toolkit's manifest). The same source gives the same bytes on every
    system: times are the commit's, and nothing is compressed."""
    source = pinned()
    commit, short = source["commit"], source["commit"][:12]
    patch = PATCH.read_bytes()
    _check_program(source, patch)
    if _checked_out() != commit:
        raise ValueError("external/hacBrewPack-src is not at commit %s" % short)
    mbedtls = EXTERNAL / ("mbedtls-%s.tar.gz" % source["mbedtls"])
    if not mbedtls.is_file():
        raise ValueError("%s is missing (run scripts/build-hacbrewpack.sh)"
                         % os.path.join("external", mbedtls.name))

    when = time.gmtime(int(_git("log", "-1", "--format=%ct", commit)))[:6]
    beside = {"README.txt": README.format(short=short, **source).encode("utf-8"),
              PATCH.name: patch, BUILDER.name: BUILDER.read_bytes(), mbedtls.name: mbedtls.read_bytes(),
              **{file.name: file.read_bytes() for file in UTF8}}
    name = "hacbrewpack-source-%s.zip" % short
    part = Path(out, name + ".tmp")
    with zipfile.ZipFile(part, "w") as packed:
        contents = [*_committed_files(commit, "hacBrewPack-" + short),
                    *((file, data, 0o644) for file, data in beside.items())]
        for file, data, mode in contents:
            entry = zipfile.ZipInfo(file, when)
            entry.create_system = 3  # Unix, also when made on Windows
            entry.external_attr = (0o100000 | mode) << 16
            packed.writestr(entry, data)
    part.replace(Path(out, name))
    return name, {"url": source["url"], "commit": commit, "license": "GPL-2.0", "source": name,
                  "mbedtls": source["mbedtls"], "patch": PATCH.name}
