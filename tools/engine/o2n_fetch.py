#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The desktop app's download helper: it fetches a checkout, that checkout's
prebuilt tools and newer versions of the app from GitHub. The app ships it in
engine/ beside the executable, so it runs without a checkout and needs nothing
but Python's standard library.

Its output is the engine's JSON lines (o2n_engine.py): "hello", then any
number of "log" and "progress", one "result" or "error", and "end".

usage: o2n_fetch.py <command> [args]

  hello
  repo <owner/repo>
      default branch and releases (tag, name, date, pre-release, and whether
      the release carries prebuilt tools for this system)
  source <owner/repo> <ref> <dir>
      the checkout of a tag or branch, as <dir>/<repo>-<12 digits of commit>.
      The ref becomes a commit first; the archive of that commit must name it.
      .o2n-source.json in the checkout records where it came from.
  toolkit <checkout>
      the prebuilt tools of the release the checkout was made from, verified
      against the release's SHA256SUMS and the toolkit's manifest (same commit,
      same system, one hash per file)
  bundled <payload> <dir>
      installs what the app carries (payload.json, source archive, tools and a
      Python), verified against payload.json, into <dir>/python/<name> and
      <dir>/checkouts/<repo>-<commit>
  updates <owner/repo> <version> [--testing]
      only says whether a newer release (with --testing also a newer test
      build) than <version> exists
  app-update <owner/repo> <version> <dir> [--testing]
      downloads that newer build of the desktop app into <dir>/<tag>/ and
      verifies the signed SHA256SUMS; installing is the app's job

Writes stay inside <dir> or the checkout. Archives are unpacked into a
temporary folder next to the target and renamed into place; links, absolute
names, names that climb out and existing targets are refused.

For the tests, O2N_GITHUB_API and O2N_GITHUB_CODELOAD replace GitHub's
addresses.
"""

import hashlib
import http.client
import json
import os
import platform
import re
import shutil
import stat
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile

PROTOCOL = "1.1"
VERSION = "1.1"
UA = "Ounce2NX-desktop"  # says nothing about the player or the computer

SOURCE_FILE = ".o2n-source.json"
PAYLOAD_FILE = "payload.json"
COMPLETE_FILE = ".o2n-complete"  # in the copy of the app's Python once it is whole
ENGINE_PATH = ("tools", "engine", "o2n_engine.py")
TOOLKIT_FILE = os.path.join("external", "toolkit.json")
# A toolkit without these is useless; a toolkit holds nothing outside these.
TOOLKIT_CRITICAL = ("build/pkp2nx-game.nso", "build/PKP2NX.nro",
                    "build/PKP2NX-Rescue.nro", "build/switch-files.json")
TOOLKIT_DIRS = ("build/", "external/bin/", "external/xlate/")

MAX_ENTRIES = 100000
MAX_UNPACKED = 4 << 30
CHUNK = 64 * 1024
PROGRESS_EVERY = 0.25  # seconds

SYSTEMS = {"win32": "windows", "darwin": "macos"}
MACHINES = {"amd64": "x86_64", "x64": "x86_64", "aarch64": "arm64"}
APP_ASSETS = {("windows", "x86_64"): "PKP2NX-windows-x86_64.zip",
              ("linux", "x86_64"): "PKP2NX-x86_64.AppImage",
              ("macos", "arm64"): "PKP2NX-macos-arm64.zip"}

COMMIT_RE = re.compile(r"[0-9a-f]{40}")
PLAIN_NAME_RE = re.compile(r"[A-Za-z0-9][A-Za-z0-9._+\-]*")
SUM_LINE_RE = re.compile(r"([0-9a-fA-F]{64})\s+\*?(\S+)\s*")
VERSION_RE = re.compile(r"v?PKP(\d+(?:\.\d+){0,3})(?:-pre(\d+))?")

OUT = sys.stdout
if hasattr(OUT, "reconfigure"):  # the app reads UTF-8, whatever the console's code page is
    OUT.reconfigure(encoding="utf-8", errors="replace")


class Failure(Exception):
    """Ends the command with an "error" line."""

    def __init__(self, code, text, fix=""):
        super().__init__(text)
        self.code = code
        self.text = text
        self.fix = fix


def emit(kind, **fields):
    line = {"t": kind}
    line.update(fields)
    OUT.write(json.dumps(line, ensure_ascii=False) + "\n")
    OUT.flush()


def progress(task, done, total, unit, text):
    emit("progress", task=task, done=done, total=total, unit=unit, text=text)


# --- Small helpers ------------------------------------------------------------

def system_tag():
    """(os, arch), spelled as in the names of the release files."""
    name = "linux" if sys.platform.startswith("linux") else SYSTEMS.get(sys.platform, sys.platform)
    machine = platform.machine().lower()
    return name, MACHINES.get(machine, machine)


def toolkit_asset():
    return "pkp2nx-toolkit-%s-%s.zip" % system_tag()


def app_asset():
    """The desktop app's release file for this system, or None."""
    return APP_ASSETS.get(system_tag())


def check_repo_name(name):
    """[owner, name] of "owner/name"."""
    parts = (name or "").split("/")
    if len(parts) == 2 and ".." not in name and \
            all(re.fullmatch(r"[\w.-]+", part, re.ASCII) for part in parts):
        return parts
    raise Failure("usage", "A GitHub repository is written owner/name, not %r." % name)


def user_path(path):
    return os.path.abspath(os.path.expanduser(path))


def stamp():
    return time.strftime("%Y-%m-%dT%H:%M:%S")


def file_sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            block = f.read(CHUNK)
            if not block:
                return digest.hexdigest()
            digest.update(block)


def read_json(path):
    """The file's JSON, or None when it cannot be read as such."""
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def write_json(path, data):
    with open(path, "w") as f:
        json.dump(data, f, indent=1)


def parse_sums(lines):
    """{file name: lower-case SHA-256} of the lines of a SHA256SUMS."""
    matches = (SUM_LINE_RE.fullmatch(line) for line in lines)
    return {m.group(2): m.group(1).lower() for m in matches if m}


class scratch_dir:
    """A temporary folder inside `parent`, removed on the way out."""

    def __init__(self, prefix, parent):
        self.prefix, self.parent = prefix, parent

    def __enter__(self):
        self.path = tempfile.mkdtemp(prefix=self.prefix, dir=self.parent)
        return self.path

    def __exit__(self, *exc):
        shutil.rmtree(self.path, ignore_errors=True)
        return False


# --- GitHub over HTTP ---------------------------------------------------------

def api_base():
    return os.environ.get("O2N_GITHUB_API", "https://api.github.com").rstrip("/")


def codeload_base():
    return os.environ.get("O2N_GITHUB_CODELOAD", "https://codeload.github.com").rstrip("/")


def http_failure(err, url):
    """The Failure for an HTTP error status."""
    headers = err.headers
    if err.code in (403, 429) and headers and headers.get("X-RateLimit-Remaining") == "0":
        reset = headers.get("X-RateLimit-Reset")
        when = "an hour"
        if reset and reset.isdigit():
            when = time.strftime("%H:%M", time.localtime(int(reset)))
        return Failure("rate_limited",
                       "GitHub's limit for downloads without an account was reached.",
                       "Try again after %s." % when)
    page = url.split("?")[0]
    if err.code == 404:
        return Failure("not_found", "Not found on GitHub: %s." % page,
                       "Is the repository private? Then clone it yourself and open that folder.")
    return Failure("http_error", "GitHub answered %d for %s." % (err.code, page))


def request(url, accept="application/vnd.github+json"):
    """The open reply to a GET."""
    question = urllib.request.Request(url)
    question.add_header("User-Agent", UA)
    question.add_header("Accept", accept)
    try:
        return urllib.request.urlopen(question, timeout=60)
    except OSError as e:
        if isinstance(e, urllib.error.HTTPError):
            raise http_failure(e, url)
        cause = e.reason if isinstance(e, urllib.error.URLError) else e
        raise Failure("network", "GitHub could not be reached (%s)." % cause,
                      "Is this computer online? Then try again later.")


def get_json(path):
    with request(api_base() + path) as reply:
        text = reply.read()
    try:
        return json.loads(text.decode("utf-8"))
    except ValueError as e:
        raise Failure("bad_answer", "GitHub sent something other than JSON for %s." % path) from e


def repo_api(owner, name, rest=""):
    return get_json("/repos/%s/%s%s" % (owner, name, rest))


def quoted(ref):
    return urllib.parse.quote(ref, safe="")


def blocks_of(reply):
    """What arrives, block by block; a broken connection is a ValueError too."""
    try:
        while block := reply.read(CHUNK):
            yield block
    except (OSError, http.client.HTTPException) as e:
        raise ValueError(e) from e


def download(url, dest, task, text):
    """Streams url into dest and returns (size, sha256). A download shorter or
    longer than the announced length is refused."""
    digest = hashlib.sha256()
    size, next_report = 0, 0.0
    with request(url, accept="application/octet-stream") as reply, open(dest, "wb") as out:
        announced = reply.headers.get("Content-Length") or ""
        expected = int(announced) if announced.isdigit() else 0
        try:
            for block in blocks_of(reply):
                out.write(block)
                digest.update(block)
                size += len(block)
                if time.time() >= next_report:
                    progress(task, size, expected, "bytes", text)
                    next_report = time.time() + PROGRESS_EVERY
            if size != (expected or size):
                raise ValueError("%d of %d bytes" % (size, expected))
        except ValueError as e:
            raise Failure("incomplete", "Not all of %s arrived (%s)." % (text, e), "Try again.")
    progress(task, size, size, "bytes", text)
    return size, digest.hexdigest()


# --- Archives -----------------------------------------------------------------

def opened(archive, *failure):
    """A zip file, or the Failure with these words if it is none."""
    try:
        return zipfile.ZipFile(archive)
    except zipfile.BadZipFile:
        raise Failure(*failure)


def safe_name(name):
    """The parts of an archive entry's path; a Failure if it could end up
    outside the folder it is unpacked into."""
    parts = [part for part in name.split("/") if part not in ("", ".")]
    for found, what in ((re.search(r"[\\\0]", name), "a backslash or a zero byte in"),
                        (re.match(r"/|[A-Za-z]:", name), "a whole path as"),
                        (".." in parts, "a way out of its folder in")):
        if found:
            raise Failure("unsafe_archive", "The archive has %s a name: %r." % (what, name))
    return parts


def check_entries(zf):
    """All entries of the archive, after its limits, names and types passed."""
    entries = zf.infolist()
    if len(entries) > MAX_ENTRIES:
        raise Failure("unsafe_archive", "The archive holds %d entries." % len(entries))
    if sum(entry.file_size for entry in entries) > MAX_UNPACKED:
        raise Failure("unsafe_archive",
                      "The archive unpacks to more than %d GiB." % (MAX_UNPACKED >> 30))
    for entry in entries:
        safe_name(entry.filename)
        if stat.S_ISLNK(entry.external_attr >> 16):
            raise Failure("unsafe_archive", "The archive holds a link: %r." % entry.filename)
    return entries


def unpack(zf, infos, into, strip=0):
    """Writes checked entries below `into` without their first `strip` parts.
    A file that is there already is an error."""
    for entry in infos:
        path = os.path.join(into, *safe_name(entry.filename)[strip:])
        if entry.is_dir():
            os.makedirs(path, exist_ok=True)
        elif path != into:
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with zf.open(entry) as data, open(path, "xb") as out:
                shutil.copyfileobj(data, out, CHUNK)
            may_run = entry.external_attr >> 16 & 0o111
            if os.name == "posix":
                os.chmod(path, 0o755 if may_run else 0o644)


# --- Source -------------------------------------------------------------------

def recorded_commit(checkout):
    """The commit in the checkout's source record, or None."""
    record = read_json(os.path.join(checkout, SOURCE_FILE))
    return None if record is None else record.get("commit")


def source_entries(zf, sha):
    """The entries of a source archive that is whole, of commit `sha`, and one
    folder."""
    # GitHub and "git archive" put the commit into the archive's comment.
    named = zf.comment.decode("ascii", "replace").strip()
    if named != sha:
        raise Failure("bad_archive", "The archive is of commit %s; it should be %s."
                      % (named or "(none)", sha))
    entries = check_entries(zf)
    if len({parts[0] for parts in (safe_name(e.filename) for e in entries) if parts}) != 1:
        raise Failure("bad_archive", "A source archive has one folder; this one does not.")
    damaged = zf.testzip()
    if damaged:
        raise Failure("bad_archive", "%s in the archive is damaged." % damaged, "Try again.")
    return entries


def install_source(archive, sha, target, work, record, what):
    """Unpacks the archive of commit `sha` as the checkout `target`, by way of
    `work` (a folder on the same drive), and records `record` in it."""
    fresh = os.path.join(work, "checkout")
    with opened(archive, "bad_archive", "The source archive is damaged.", "Try again.") as zf:
        unpack(zf, source_entries(zf, sha), fresh, strip=1)
    if not os.path.isfile(os.path.join(fresh, *ENGINE_PATH)):
        raise Failure("not_ounce2nx", "%s has no %s, so this app cannot work with it."
                      % (what, "/".join(ENGINE_PATH)))
    write_json(os.path.join(fresh, SOURCE_FILE), dict(record, fetched=stamp()))
    os.rename(fresh, target)


def read_source(checkout):
    """The record install_source left."""
    record = read_json(os.path.join(checkout, SOURCE_FILE))
    if not isinstance(record, dict):
        raise Failure("not_downloaded", "This app did not download %s: it has no %s."
                      % (checkout, SOURCE_FILE), "Build the tools from source instead (Setup).")
    empty = [key for key in ("owner", "repo", "ref", "commit")
             if not isinstance(record.get(key), str) or not record[key]]
    if empty:
        raise Failure("not_downloaded", "%s of %s does not say the %s."
                      % (SOURCE_FILE, checkout, empty[0]))
    return record


# --- Toolkit ------------------------------------------------------------------

def read_manifest(zf, asset):
    try:
        return json.loads(zf.read("manifest.json").decode("utf-8"))
    except (KeyError, ValueError):
        raise Failure("bad_toolkit", "%s has no readable manifest.json." % asset)


def check_manifest(manifest, asset, commit):
    """The toolkit must be of the checkout's commit and of this system."""
    system, arch = system_tag()
    if manifest.get("commit") != commit:
        raise Failure("bad_toolkit", "%s was built from commit %s, the checkout is %s."
                      % (asset, str(manifest.get("commit"))[:12], commit[:12]))
    if (manifest.get("os"), manifest.get("arch")) != (system, arch):
        raise Failure("bad_toolkit", "%s is for %s-%s."
                      % (asset, manifest.get("os"), manifest.get("arch")))


def check_file_list(entries, listed, asset):
    """Archive and manifest must name the same files, all in allowed places."""
    present = {"/".join(safe_name(e.filename)) for e in entries if not e.is_dir()}
    for name in sorted(present - {"manifest.json"}):
        if not name.startswith(TOOLKIT_DIRS):
            raise Failure("unsafe_archive", "%s holds %s, outside %s."
                          % (asset, name, ", ".join(TOOLKIT_DIRS)))
        if name not in listed:
            raise Failure("bad_toolkit", "%s holds %s, which its manifest does not list."
                          % (asset, name))
    absent = (set(listed) | set(TOOLKIT_CRITICAL)) - present
    if absent:
        raise Failure("bad_toolkit", "%s lacks %s." % (asset, min(absent)))


def install_toolkit(archive, want, digest, checkout, src, work):
    """Verifies the toolkit archive `want` and moves its files into the
    checkout. Returns their names. `src` has the checkout's commit and ref."""
    fresh = os.path.join(work, "toolkit")
    with opened(archive, "bad_toolkit", "%s is damaged." % want) as zf:
        entries = check_entries(zf)
        manifest = read_manifest(zf, want)
        check_manifest(manifest, want, src["commit"])
        hashes = manifest.get("files") or {}
        check_file_list(entries, hashes, want)
        unpack(zf, [e for e in entries if e.filename != "manifest.json"], fresh)

    # {name: (where it is, where it goes)}. Every hash is checked before the first file moves.
    moves = {name: [os.path.join(top, *name.split("/")) for top in (fresh, checkout)]
             for name in sorted(hashes)}
    for name, (unpacked, _) in moves.items():
        if file_sha256(unpacked) != hashes[name]:
            raise Failure("hash_mismatch", "%s in %s does not match its manifest." % (name, want))
    for unpacked, final in moves.values():
        os.makedirs(os.path.dirname(final), exist_ok=True)
        if os.path.isdir(final) and not os.path.islink(final):
            raise Failure("exists", "%s is a folder." % final)
        os.replace(unpacked, final)

    record = os.path.join(checkout, TOOLKIT_FILE)
    os.makedirs(os.path.dirname(record), exist_ok=True)
    write_json(record + ".tmp", dict(manifest, asset=want, asset_sha256=digest, ref=src["ref"],
                                     installed=stamp()))
    os.replace(record + ".tmp", record)
    return list(moves)


def toolkit_installed(target, sha, digest):
    """Whether the checkout already has the toolkit with this commit and archive
    hash: all its files are there and the critical ones are unchanged."""
    record = read_json(os.path.join(target, TOOLKIT_FILE))
    if not isinstance(record, dict):
        return False
    if record.get("commit") != sha or record.get("asset_sha256") != digest:
        return False
    hashes = record.get("files")
    if not isinstance(hashes, dict):
        return False

    def path(name):
        return os.path.join(target, *safe_name(name))

    try:
        if not all(os.path.isfile(path(name)) for name in hashes):
            return False
        return all(name in hashes and file_sha256(path(name)) == hashes[name]
                   for name in TOOLKIT_CRITICAL)
    except (Failure, OSError):
        return False


# --- What the app carries -----------------------------------------------------

def copy_python(source, dest):
    """The folder source as dest, with progress lines."""
    total = sum(len(files) for _, _, files in os.walk(source))
    copied = 0

    def copy_one(*pair):
        nonlocal copied
        shutil.copy2(*pair)
        copied += 1
        if copied % 250 == 0:
            progress("python", copied, total, "files", "Copying Python")

    progress("python", 0, total, "files", "Copying Python")
    shutil.copytree(source, dest, symlinks=True, copy_function=copy_one)
    return total


def install_python(payload, parent, name):
    """Copies the payload's Python to <parent>/python/<name>, unless a finished
    copy is there; returns the interpreter's path."""
    if not (isinstance(name, str) and PLAIN_NAME_RE.fullmatch(name)):
        raise Failure("bad_payload", "%s does not say which Python the app has." % PAYLOAD_FILE)
    program = os.path.join(*(("python.exe",) if os.name == "nt" else ("bin", "python3")))
    carried, place = os.path.join(payload, "python"), os.path.join(parent, "python")
    if not os.path.isfile(os.path.join(carried, program)):
        raise Failure("bad_payload", "The app has lost its Python.", "Download the app again.")
    final = os.path.join(place, name)
    if not all(os.path.isfile(os.path.join(final, file)) for file in (COMPLETE_FILE, program)):
        os.makedirs(place, exist_ok=True)
        with scratch_dir(".o2n-python-", place) as work:
            fresh = os.path.join(work, "copy")
            total = copy_python(carried, fresh)
            with open(os.path.join(fresh, COMPLETE_FILE), "w") as f:
                print(name, file=f)
            if os.path.exists(final):  # left over from a copy that was cut off
                shutil.rmtree(final)
            os.rename(fresh, final)
            progress("python", total, total, "files", "Python copied")
    return os.path.join(final, program)


def payload_file(payload, doc, key):
    """The path of the payload's file `key`, once its hash matched."""
    name = doc.get(key)
    if not isinstance(name, str) or not PLAIN_NAME_RE.fullmatch(name):
        raise Failure("bad_payload", "%s names no %s." % (PAYLOAD_FILE, key))
    path = os.path.join(payload, name)
    if not os.path.isfile(path) or file_sha256(path) != doc.get(key + "_sha256"):
        raise Failure("hash_mismatch", "%s does not match %s." % (name, PAYLOAD_FILE),
                      "Download the app again.")
    return path


def read_payload(payload):
    """payload.json with the parts of it checked that say what the app carries:
    owner, repo, commit, and ref, which is the commit if there is none."""
    doc = read_json(os.path.join(payload, PAYLOAD_FILE))
    if doc is None:
        raise Failure("no_payload", "The app was made without a version to install.")
    if not isinstance(doc, dict) or not COMMIT_RE.fullmatch(str(doc.get("commit"))):
        raise Failure("bad_payload", "%s does not say which commit the app has." % PAYLOAD_FILE)
    check_repo_name("%s/%s" % (doc.get("owner"), doc.get("repo")))
    ref = doc.get("ref")
    return dict(doc, ref=ref if ref and isinstance(ref, str) else doc["commit"])


def cmd_bundled(payload, parent):
    """Nothing is run from the app's own folder afterwards: an AppImage's
    vanishes when the app closes, and a shader pack build lasts longer."""
    payload, parent = map(user_path, (payload, parent))
    doc = read_payload(payload)
    commit = doc["commit"]
    source, toolkit = (payload_file(payload, doc, key) for key in ("source", "toolkit"))
    python = install_python(payload, parent, doc.get("python"))

    checkouts = os.path.join(parent, "checkouts")
    target = os.path.join(checkouts, doc["repo"] + "-" + commit[:12])
    there = os.path.exists(target)
    if there and recorded_commit(target) != commit:
        raise Failure("exists", "%s is in the way: it is not what the app put there." % target,
                      "Delete that folder.")
    if not there:
        os.makedirs(checkouts, exist_ok=True)
        progress("source", 0, 0, "", "Unpacking the source")
        about = {key: doc[key] for key in ("owner", "repo", "ref", "commit")}
        about.update(origin="app", archive_sha256=doc["source_sha256"],
                     archive_size=os.path.getsize(source))
        with scratch_dir(".o2n-app-", checkouts) as work:
            install_source(source, commit, target, work, about, "The app's source")
    if not toolkit_installed(target, commit, doc["toolkit_sha256"]):
        progress("toolkit", 0, 0, "", "Unpacking the tools")
        with scratch_dir(".o2n-toolkit-", target) as work:
            install_toolkit(toolkit, os.path.basename(toolkit), doc["toolkit_sha256"], target,
                            doc, work)
    return {"dir": target, "commit": commit, "python": python, "existing": there}


# --- Commands that talk to GitHub ---------------------------------------------

class GitHub:
    """One repository, by its name "owner/name"."""

    def __init__(self, repository):
        self.owner, self.name = check_repo_name(repository)

    def get(self, rest=""):
        return repo_api(self.owner, self.name, rest)

    def recent(self):
        """Its last releases, drafts too."""
        found = self.get("/releases?per_page=30")
        return found if isinstance(found, list) else []

    def files_of(self, tag):
        """{file name: GitHub's record of it} of the release with this tag."""
        return assets_by_name(self.get("/releases/tags/" + quoted(tag)))


def assets_by_name(release):
    return {a.get("name"): a for a in release.get("assets") or []}


def cmd_repo(repository):
    github = GitHub(repository)
    branch = github.get().get("default_branch")
    kit = toolkit_asset()
    rows = []
    for release in github.recent():
        if release.get("draft"):
            continue
        tag = release.get("tag_name")
        rows.append({"tag": tag, "name": release.get("name") or tag,
                     "date": (release.get("published_at") or "")[:10],
                     "prerelease": bool(release.get("prerelease")),
                     "toolkit": {kit, "SHA256SUMS"} <= assets_by_name(release).keys()})
    return {"owner": github.owner, "repo": github.name, "default_branch": branch, "releases": rows,
            "toolkit_asset": kit}


def commit_of(github, ref):
    """The commit a tag or branch stands for now."""
    if ref[:1] in ("", "-") or "\0" in ref:
        raise Failure("usage", "No tag or branch can be called %r." % ref)
    answer = github.get("/commits/" + quoted(ref))
    commit = answer.get("sha") if isinstance(answer, dict) else None
    if not COMMIT_RE.fullmatch(commit or ""):
        raise Failure("bad_answer", "GitHub did not say which commit %s is." % ref)
    return commit


def cmd_source(repository, ref, parent):
    github, parent = GitHub(repository), user_path(parent)
    commit = commit_of(github, ref)
    label = "%s at %s" % (repository, ref)
    emit("log", level="info", text="%s is commit %s" % (label, commit))
    target = os.path.join(parent, github.name + "-" + commit[:12])
    there = os.path.exists(target)
    if there and recorded_commit(target) != commit:
        raise Failure("exists", "There is something else at %s already." % target,
                      "Delete it, or open it as a folder of your own.")
    if not there:
        os.makedirs(parent, exist_ok=True)
        with scratch_dir(".o2n-fetch-", parent) as work:
            packed = os.path.join(work, "source.zip")
            size, digest = download("%s/%s/%s/zip/%s" % (codeload_base(), github.owner, github.name,
                                                         commit), packed, "source", "the source")
            install_source(packed, commit, target, work, {
                "owner": github.owner, "repo": github.name, "ref": ref, "commit": commit,
                "archive_sha256": digest, "archive_size": size}, label)
    return {"dir": target, "commit": commit, "existing": there}


def cmd_toolkit(checkout):
    checkout = user_path(checkout)
    source = read_source(checkout)
    ref, kit = source["ref"], toolkit_asset()
    github = GitHub("%s/%s" % (source["owner"], source["repo"]))
    try:
        files = github.files_of(ref)
        lacks = [name for name in (kit, "SHA256SUMS") if name not in files]
        why = "Release %s comes without %s." % (ref, lacks[0]) if lacks else None
    except Failure as failure:
        if failure.code != "not_found":
            raise
        why = "Only releases have prebuilt tools, and %s is none." % ref
    if why:
        raise Failure("no_toolkit", why, "Build the tools from source (Setup).")

    with scratch_dir(".o2n-toolkit-", checkout) as work:
        def fetch(name, text):
            path = os.path.join(work, name)
            return path, download(files[name]["browser_download_url"], path, "toolkit", text)[1]

        listing, _ = fetch("SHA256SUMS", "SHA256SUMS")
        with open(listing, encoding="utf-8", errors="replace") as f:
            expected = parse_sums(f).get(kit)
        if expected is None:
            raise Failure("bad_toolkit", "SHA256SUMS of %s does not list %s." % (ref, kit))
        packed, digest = fetch(kit, "the prebuilt tools")
        if digest != expected:
            raise Failure("hash_mismatch", "%s is not the file that SHA256SUMS lists." % kit,
                          "Try once more. If it happens again, tell the makers of the release.")
        installed = install_toolkit(packed, kit, digest, checkout, source, work)
    return {"installed": installed, "commit": source["commit"], "ref": ref}


# --- Newer versions -----------------------------------------------------------

def version_key(text):
    """A sortable key for PKP1.1 or vPKP1.2-pre1, else None. Test builds come
    before their full release: PKP1.2-pre3 < PKP1.2 < PKP1.2.1-pre1."""
    m = VERSION_RE.fullmatch(text or "")
    if not m:
        return None
    numbers = [int(part) for part in m.group(1).split(".")]
    numbers.extend([0] * (4 - len(numbers)))
    test = m.group(2)
    tail = [1, 0] if test is None else [0, int(test)]
    return tuple(numbers + tail)


def newest_releases(releases):
    """{"release" / "test": (key, tag, page)} of the newest of each kind.
    Drafts and tags that are no version (the "testing" feed) do not count."""
    newest = {}
    for entry in releases if isinstance(releases, list) else []:
        if not isinstance(entry, dict) or entry.get("draft"):
            continue
        tag = entry.get("tag_name") or ""
        key = version_key(tag)
        if key is None:
            continue
        kind = "test" if entry.get("prerelease") else "release"
        if kind not in newest or newest[kind][0] < key:
            newest[kind] = (key, tag, entry.get("html_url") or "")
    return newest


def decide_update(releases, current, testing):
    """What, in GitHub's release list, is newer than the version `current`."""
    have = version_key(current)
    if have is None:
        raise Failure("usage", "%r is not a PKP2NX version." % current)
    newest = newest_releases(releases)
    state, best = None, have
    for kind in ("release", "test") if testing else ("release",):
        if kind in newest and newest[kind][0] > best:
            state, best = kind, newest[kind][0]
    if state is None:
        return {"state": "up_to_date", "current": current}
    _, tag, page = newest[state]
    return {"state": state, "current": current,
            "version": tag[1:] if tag.startswith("v") else tag,
            "url": page if page.startswith("https://github.com/") else "", "tag": tag}


def cmd_updates(repository, version, testing=False):
    return decide_update(GitHub(repository).recent(), version, testing)


# --- The release signature ----------------------------------------------------
# The key that signs the console's updates (games/pokopia/swupd_key.h.in,
# fingerprint 6c55c3b9c8c04488) signs each release's tag and SHA256SUMS too:
# SHA256SUMS.sig is the raw Ed25519 signature of signed_message().

PROD_KEY = bytes.fromhex("6c55c3b9c8c04488d7ef8a0f5b4a428f98263abdcd4c1c2607a1fbda896bbfda")

# Ed25519 verification after RFC 8032, with the standard library only. Points
# are (X, Y, Z) on -x^2 + y^2 = 1 + d x^2 y^2; the addition law used has no
# exceptional cases on this curve, so it doubles too.
_P = (1 << 255) - 19
_L = (1 << 252) + 27742317777372353535851937790883648493
_D = -121665 * pow(121666, -1, _P) % _P
_ROOT_MINUS_ONE = pow(2, (_P - 1) // 4, _P)
_NEUTRAL = (0, 1, 1)


def _add(first, second):
    x1, y1, z1 = first
    x2, y2, z2 = second
    zz = z1 * z2 % _P
    square = zz * zz % _P
    xx = x1 * x2 % _P
    yy = y1 * y2 % _P
    dxy = _D * xx * yy % _P
    low, high = square - dxy, square + dxy
    cross = (x1 + y1) * (x2 + y2) - xx - yy
    return (zz * low * cross % _P, zz * high * (yy + xx) % _P, low * high % _P)


def _times(scalar, point):
    total = _NEUTRAL
    for bit in bin(scalar)[2:]:
        total = _add(total, total)
        if bit == "1":
            total = _add(total, point)
    return total


def _same(a, b):
    return not ((a[0] * b[2] - b[0] * a[2]) % _P or (a[1] * b[2] - b[1] * a[2]) % _P)


def _decode(encoded):
    """The point of a 32-byte encoding, or None if there is none."""
    number = int.from_bytes(encoded, "little")
    odd, y = divmod(number, 1 << 255)
    if y >= _P:
        return None
    if y == 1:  # x = 0, which has no odd form
        return None if odd else (0, 1, 1)
    x_squared = (y * y - 1) * pow(_D * y * y + 1, -1, _P) % _P
    x = pow(x_squared, (_P + 3) // 8, _P)
    if x * x % _P != x_squared:
        x = x * _ROOT_MINUS_ONE % _P
        if x * x % _P != x_squared:
            return None
    # For y = -1 an odd x = 0 passes, as _P, which is 0 in the field.
    if x & 1 != odd:
        x = _P - x
    return (x, y, 1)


_BASE = _decode((4 * pow(5, -1, _P) % _P).to_bytes(32, "little"))


def ed25519_ok(public, msg, sig):
    """Whether sig is public's Ed25519 signature of msg."""
    if len(public) != 32 or len(sig) != 64:
        return False
    encoded_r, s = sig[:32], int.from_bytes(sig[32:], "little")
    key, r = _decode(public), _decode(encoded_r)
    if key is None or r is None or s >= _L:
        return False
    challenge = hashlib.sha512(encoded_r + public + msg).digest()
    k = int.from_bytes(challenge, "little") % _L
    return _same(_times(s, _BASE), _add(r, _times(k, key)))


def signed_message(tag, sums):
    """The signed bytes: the tag is part of them, so that the signed list of an
    older release does not pass under a newer tag."""
    return b"".join((b"PKP2NX release ", tag.encode("utf-8"), b"\n", sums))


# --- Desktop app update: download and verify; the app installs ----------------

def asset_url(asset):
    """Where a release file is: on github.com, or on the tests' stand-in."""
    url = asset.get("browser_download_url") or ""
    allowed = ["https://github.com/"]
    stand_in = os.environ.get("O2N_GITHUB_API")
    if stand_in:
        allowed.append(stand_in.rstrip("/") + "/")
    if not url.startswith(tuple(allowed)):
        raise Failure("bad_answer", "GitHub named an unexpected download address: %s." % url)
    return url


def read_bytes(path):
    with open(path, "rb") as f:
        return f.read()


def cmd_app_update(repository, version, parent, testing=False, key=PROD_KEY):
    """A test build only with --testing, which the app passes only when the
    player asked for test builds in Settings."""
    github = GitHub(repository)
    found = decide_update(github.recent(), version, testing)
    if found["state"] not in ("release", "test"):
        return found
    want = app_asset()
    if want is None:
        raise Failure("no_app", "There is no desktop app download for this system.",
                      "Download it by hand from the release page.")
    tag, version = found["tag"], found["version"]
    assets = github.files_of(tag)
    for needed in (want, "SHA256SUMS", "SHA256SUMS.sig"):
        if needed not in assets:
            raise Failure("no_app", "Release %s has no %s, so it cannot update the app by itself."
                          % (version, needed), "Download it by hand from the release page.")
    folder = os.path.join(user_path(parent), tag)
    os.makedirs(folder, exist_ok=True)

    def fetch(filename, text):
        dest = os.path.join(folder, filename)
        if filename == want:  # takes its name only once it is verified
            dest += ".part"
        return dest, download(asset_url(assets[filename]), dest, "app", text)[1]

    lists = [fetch(n, n)[0] for n in ("SHA256SUMS", "SHA256SUMS.sig")]
    sums_bytes, signature = map(read_bytes, lists)
    if not ed25519_ok(key, signed_message(tag, sums_bytes), signature):
        raise Failure("bad_signature", "The release's checksum list is not signed by PKP2NX's "
                      "key, so it was not installed.",
                      "Download the app by hand from the release page, and report this.")
    sums = parse_sums(sums_bytes.decode("utf-8", "replace").splitlines())
    if want not in sums:
        raise Failure("bad_app", "SHA256SUMS of %s does not list %s." % (version, want))
    partial, digest = fetch(want, "PKP2NX " + version)
    if digest != sums[want]:
        os.remove(partial)
        raise Failure("hash_mismatch", "The download does not match its checksum.",
                      "Try again; if it stays, the release is broken.")
    path = os.path.join(folder, want)
    os.replace(partial, path)
    return dict(found, file=path, asset=want)


# --- Command line -------------------------------------------------------------

# What each command does and is given.
COMMANDS = {
    "hello": (dict, ""),
    "repo": (cmd_repo, "<owner/repo>"),
    "source": (cmd_source, "<owner/repo> <ref> <dir>"),
    "toolkit": (cmd_toolkit, "<checkout>"),
    "bundled": (cmd_bundled, "<payload> <dir>"),
    "updates": (cmd_updates, "<owner/repo> <version> [--testing]"),
    "app-update": (cmd_app_update, "<owner/repo> <version> <dir> [--testing]"),
}


def run(argv):
    name, given = (argv[0], argv[1:]) if argv else (None, [])
    if name not in COMMANDS:
        raise Failure("usage", "commands: " + ", ".join(COMMANDS))
    command, wants = COMMANDS[name]
    options = {}
    if "[--testing]" in wants:
        options["testing"] = "--testing" in given
        given = [word for word in given if word != "--testing"]
    if len(given) != wants.count("<"):
        raise Failure("usage", "usage: %s %s" % (name, wants))
    return command(*given, **options)


def main(argv):
    emit("hello", protocol=PROTOCOL, engine="o2n-fetch", version=VERSION,
         platform="-".join(system_tag()))
    kind = "error"
    try:
        answer = {"data": run(argv)}
        kind = "result"
    except Failure as failure:
        answer = {"code": failure.code, "text": failure.text, "fix": failure.fix}
    except Exception as crash:  # the app must get JSON, never a traceback
        answer = {"code": "internal", "text": "%s: %s" % (type(crash).__name__, crash), "fix": ""}
    emit(kind, **answer)
    emit("end", ok=kind == "result")
    return 0 if kind == "result" else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
