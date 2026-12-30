# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The two build tools (uam and the translator): how they are found and
stamped, which uam built a work folder or a pack, and which results of an
older uam a newer one would repeat."""
import hashlib
import json
import os
import re
import struct
import subprocess

from o2n_shb_files import put_text

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CREATE_NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)
UAM_CHANGES = os.path.join(ROOT, "tools", "shaders", "uam", "changes.json")
UAM_RECORD = "shaders.uam.json"  # beside a pack; tools/host/o2n_shpack.py removes it
HEX16 = re.compile("[0-9a-f]{16}")
# Files a translator published with its own .NET runtime has beside it.
RUNTIME_MARKS = ("libcoreclr.so", "libcoreclr.dylib", "coreclr.dll")


def is_id(value):
    return HEX16.fullmatch(str(value)) is not None


def is_assembly(xlate):
    """Whether the translator is .NET files; if not it is one program that
    needs no .NET (a phone's, scripts/build-phone-tools.sh)."""
    return xlate.lower().endswith(".dll")


def xlate_path(root):
    """The checkout's translator; the assembly's place when there is none."""
    assembly = os.path.join(root, "external", "xlate", "o2n_xlate.dll")
    program = os.path.splitext(assembly)[0]
    alone = os.path.isfile(program) and not os.path.isfile(assembly)
    return program if alone else assembly


def xlate_argv(dll):
    """The command that starts the translator: its launcher when it brings
    the runtime with it, else dotnet on the assembly."""
    dll = os.path.abspath(dll)
    if not is_assembly(dll):
        return [dll]
    folder = os.path.dirname(dll)
    launcher = os.path.splitext(dll)[0] + (".exe" if os.name == "nt" else "")
    bundled = any(os.path.isfile(os.path.join(folder, mark)) for mark in RUNTIME_MARKS)
    return [launcher] if bundled and os.path.isfile(launcher) else ["dotnet", dll]


def uam_path(root, path=None):
    """The compiler to run: the checkout's build unless a path is given. On
    Windows a name lacking .exe finds the .exe."""
    windows = os.name == "nt"
    if path is None:
        built = os.path.join(root, "external", "bin", "o2n-uam")
        if windows and (os.path.isfile(built + ".exe") or not os.path.isfile(built)):
            built += ".exe"
        return built
    if windows and not path.lower().endswith(".exe") and os.path.isfile(path + ".exe"):
        path += ".exe"
    return path


def file_hash(paths):
    """16 hex digits over the names and contents of the files."""
    digest = hashlib.sha256()
    for path in sorted(paths):
        digest.update(os.path.basename(path).encode() + b"\0")
        with open(path, "rb") as stream:
            while True:
                chunk = stream.read(1 << 20)
                if not chunk:
                    break
                digest.update(chunk)
    return digest.hexdigest()[:16]


def uam_source_id(uam):
    """What `o2n-uam --o2n-id` answers (the stamp of its source); "" for a
    binary that has no such answer."""
    try:
        done = subprocess.run([uam, "--o2n-id"], capture_output=True, encoding="utf-8",
                              errors="replace", timeout=60, creationflags=CREATE_NO_WINDOW)
    except (OSError, subprocess.SubprocessError):
        return ""
    answer = done.stdout.strip()
    if done.returncode or not is_id(answer):
        return ""
    return answer


def translator_files(dll):
    """The files whose content says which translator this is: the id of its
    source that scripts/build-shader-tools.sh leaves beside it. A .NET update
    changes the dlls but not what they write, so they only count for a
    translator that has no such id."""
    source = os.path.splitext(os.path.abspath(dll))[0] + ".source"
    try:
        with open(source, encoding="ascii") as stream:
            if is_id(stream.read().strip()):
                return [source]
    except (OSError, ValueError):
        pass
    if not is_assembly(dll):
        return [dll]
    folder = os.path.dirname(source)
    return [os.path.join(folder, n) for n in os.listdir(folder) if n.endswith(".dll")]


def tool_hashes(opts):
    """The stamp of this build's tools. The translator's covers its source
    and the --host file."""
    parts = translator_files(opts.xlate)
    if opts.host:
        parts.append(opts.host)
    stamp = {"uam": file_hash([opts.uam])}
    stamp["uam_id"] = uam_source_id(opts.uam)
    stamp["xlate"] = file_hash(parts)
    return stamp


def known_uams(tools, before):
    """Gives tools its "uam_ids" table, binary hash to source id: what the
    work folder's earlier stamp listed or named, plus this build's uam. No
    entry ever goes, because old results stay in the folder, and the table
    travels with it to a computer whose uam has no history of them."""
    table = {}
    if isinstance(before, dict):
        listed = before.get("uam_ids")
        if isinstance(listed, dict):
            table = {str(b): str(i) for b, i in listed.items() if is_id(b) and is_id(i)}
        binary, source = before.get("uam") or "", before.get("uam_id") or ""
        if is_id(binary) and is_id(source):
            table[str(binary)] = str(source)
    if tools.get("uam_id"):
        table[tools["uam"]] = tools["uam_id"]
    tools["uam_ids"] = table
    return tools


def write_tools(work, tools):
    put_text(os.path.join(work, "tools.json"), json.dumps(tools))


def save_learned(opts, learned):
    """Records in tools.json the older binaries a compile pass put a name to."""
    table = opts.tools.setdefault("uam_ids", {})
    fresh = {b: i for b, i in learned.items() if table.get(b) != i}
    if not fresh:
        return
    table.update(fresh)
    write_tools(opts.work, opts.tools)


def record_path(pack):
    return os.path.join(os.path.dirname(os.path.abspath(pack)), UAM_RECORD)


def write_uam_record(pack, tools):
    """Leaves beside the pack the name of the uam it was made with, which a
    front end reads to tell whether the pack is due for a rebuild."""
    named = {"uam": tools["uam"], "uam_id": tools.get("uam_id") or ""}
    put_text(record_path(pack), json.dumps(named) + "\n")


def read_uam_record(pack):
    """The pair (uam hash, uam source id) recorded beside the pack, each None
    when not there."""
    try:
        with open(record_path(pack)) as stream:
            found = json.load(stream)
        binary = str(found["uam"])
        source = str(found.get("uam_id") or "")
    except (OSError, ValueError, LookupError, TypeError, AttributeError):
        return None, None
    return binary or None, source or None


def has_constants(module):
    """Whether a one-program dksh carries constant data; an unreadable one
    counts as carrying it."""
    try:
        program = struct.unpack_from("<I", module, 16)[0]
        return struct.unpack_from("<I", module, program + 16)[0] != 0
    except (TypeError, struct.error):
        return True


def parse_rule(tests):
    """A change's rule as (kind, pattern) pairs. None, meaning the change may
    touch every shader, for no rule or a test not known here."""
    if not isinstance(tests, list):
        return None
    parsed = []
    for test in tests:
        if test == {"constant_data": True}:
            parsed.append(("constant_data", None))
        elif isinstance(test, dict) and list(test) == ["glsl"]:
            parsed.append(("glsl", re.compile(test["glsl"])))
        else:
            return None
    return parsed


class UamChanges:
    """Judges by tools/shaders/uam/changes.json whether a module made by an
    earlier uam is still what the present one would make: every version since
    needs a rule, and no rule may reach the shader. Saved results are not
    rewritten, so each is judged from the version that really made it."""

    def __init__(self, uam, new_id, known=None):
        """known: the work folder's uam_ids, consulted after changes.json and
        the history this computer's builds of uam left beside it."""
        self.new_id = new_id
        # Names found for results that have none of their own.
        self.learned = {}
        self.order, self.rules, self.binaries = {}, [], {}
        self._load(UAM_CHANGES)
        try:
            with open(uam + ".history") as stream:
                for fields in map(str.split, stream):
                    if len(fields) == 2:
                        self.binaries.setdefault(*fields)
        except OSError:
            pass
        if known:
            for binary, source in known.items():
                self.binaries.setdefault(binary, source)

    def _load(self, path):
        try:
            with open(path) as stream:
                listing = json.load(stream)
            for position, change in enumerate(listing["changes"]):
                self.order[change["id"]] = position
                self.rules.append(parse_rule(change.get("rule")))
            named = listing.get("binaries", {}).items()
            self.binaries = {str(b): str(i) for b, i in named}
        except (OSError, ValueError, LookupError, TypeError, AttributeError, re.error):
            # An unusable list keeps nothing.
            self.order, self.rules = {}, []

    def steps(self, old_id):
        """The rules between old_id and the present uam. None when either is
        unlisted, the present one is the older, or a rule is missing."""
        first = self.order.get(old_id)
        last = self.order.get(self.new_id)
        if first is None or last is None or last < first:
            return None
        span = self.rules[first + 1:last + 1]
        return None if None in span else span

    def id_of(self, binary, source_id=None):
        return source_id if source_id else self.binaries.get(binary)

    def keeps(self, memo, glsl, dksh):
        """Whether the saved result `memo` (module dksh, source glsl, both
        bytes) stands.
        Failures and builds without 'precise' never do: a newer uam may
        manage them."""
        if memo.get("note") or memo.get("rc") != 0:
            return False
        binary, recorded = memo.get("uam"), memo.get("uam_id")
        old_id = self.id_of(binary, recorded)
        if binary and old_id and not recorded:
            self.learned[str(binary)] = old_id
        rules = self.steps(old_id)
        if rules is None:
            return False
        source = None
        for kind, pattern in (test for rule in rules for test in rule):
            if kind != "glsl":
                if has_constants(dksh):
                    return False
                continue
            if source is None:
                source = glsl.decode(errors="replace")
            if pattern.search(source):
                return False
        return True


def uam_reaches(uam, old_hash, old_id=None):
    """Whether a pack built by another uam would come out differently with
    this one: the binaries differ and a rule since then is not empty, or the
    old version cannot be placed. The desktop engine asks this."""
    if file_hash([uam]) == old_hash:
        return False
    judge = UamChanges(uam, uam_source_id(uam))
    rules = judge.steps(judge.id_of(old_hash, old_id))
    return True if rules is None else any(rules)
