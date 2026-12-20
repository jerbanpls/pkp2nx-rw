#!/usr/bin/env python3
"""The ffmpeg the Windows toolkit brings for the movie step (re-encoding a
game's movies, tools/host/o2n_movies.py): a prebuilt LGPL-3.0 build with
libvpx (VP9), pinned by its SHA-256. scripts/build-toolkit.py puts its
programs and libraries into external/bin/ffmpeg/; the engine puts that
folder first on the PATH (tools/engine/o2n_engine.py, use_bundled_ffmpeg).

Its licences: third_party/licenses/FFmpeg-LGPL-3.0.txt and
FFmpeg-Windows-sources.txt (every library the build recipe holds, with its
source and commit).
"""

import hashlib
import os
import shutil
import tempfile
import urllib.request
import zipfile

RELEASE = "autobuild-2026-11-30-12-45"
NAME = "ffmpeg-n9.1-7-gb19b76de55-win64-lgpl-shared-9.1"
FILE = NAME + ".zip"
SHA256 = "6a8af335105d39a89a4314b03d913e5e2d37a54301ba3c88e9d4a02b04fdced7"
URL = "https://github.com/BtbN/FFmpeg-Builds/releases/download/%s/%s" % (RELEASE, FILE)
# What the movie step runs, and the libraries those load (ffplay is left out).
FILES = ("ffmpeg.exe", "ffprobe.exe", "avcodec-63.dll", "avdevice-63.dll", "avfilter-12.dll",
         "avformat-63.dll", "avutil-61.dll", "swresample-7.dll", "swscale-10.dll")
SOURCE = {"build": URL, "sha256": SHA256, "licence": "LGPL-3.0-or-later",
          "ffmpeg": "https://git.ffmpeg.org/ffmpeg.git commit b19b76de55 (n9.1-7)",
          "recipe": "https://github.com/BtbN/FFmpeg-Builds commit "
                    "c749f2e6531ef8ff4b83c5babe7af739d5243aa6"}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def fetch(cache_dir, url=URL, digest=SHA256):
    """The pinned zip in cache_dir, downloaded once; refused when its SHA-256
    differs."""
    os.makedirs(cache_dir, exist_ok=True)
    cache = os.path.join(cache_dir, FILE)
    if os.path.isfile(cache) and sha256(cache) == digest:
        return cache
    with tempfile.TemporaryDirectory(prefix="o2n-ffmpeg-", dir=cache_dir) as work:
        part = os.path.join(work, FILE)
        with urllib.request.urlopen(url, timeout=120) as r, open(part, "wb") as f:
            shutil.copyfileobj(r, f)
        if sha256(part) != digest:
            raise ValueError("%s does not match its pinned SHA-256" % FILE)
        os.replace(part, cache)
    return cache


def extract(archive, out_dir):
    """[(path in the toolkit, file on disk)] of FILES, from bin/ of the zip."""
    os.makedirs(out_dir, exist_ok=True)
    found = []
    with zipfile.ZipFile(archive) as z:
        names = {n.lower(): n for n in z.namelist()}
        for f in FILES:
            n = names.get((NAME + "/bin/" + f).lower())
            if not n:
                raise ValueError("%s lacks bin/%s" % (os.path.basename(archive), f))
            dst = os.path.join(out_dir, f)
            with z.open(n) as src, open(dst, "wb") as d:
                shutil.copyfileobj(src, d)
            found.append(("external/bin/ffmpeg/" + f, dst))
    return found
