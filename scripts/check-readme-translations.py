#!/usr/bin/env python3
"""Checks that every README translation (README.<lang>.md) was made from the
English README's current player sections.

Each translation starts with a line
    <!-- i18n source: <sha256 of the English sections> -->
naming the English text it translates. When a translated section of README.md
changes, the hash changes and this check fails until each translation carries
the change and its new hash.

It also checks that README.md and every translation name the version in
include/o2n/version.h: the latest release, the headings, and the changelog
link. The known issues in docs/faq.md must be about that version too. A test
version (-pre) is not checked: these pages stay on the last release then.

usage: scripts/check-readme-translations.py          check every translation
       scripts/check-readme-translations.py --hash   print the current hash
"""
import glob
import hashlib
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# The English sections the translations carry, by heading. The intro is the
# text before the first of them. Rename here when a heading is renamed. The
# version comes from version.h, so a heading with an old one is an error.
SECTIONS = ["## Website", "## What's New in {v}", "## Updating to {v}", "### What You Need",
            "### Quick Start", "## FAQ", "## Legal"]
VERSIONED = ["## What's New in {v}", "### Known Issues in {v}", "## Updating to {v}"]
FAQ = "docs/faq.md"
FAQ_HEADING = "### What are the known issues in {v}, and what is being worked on?"
LANGS = ["pt-BR", "pt-PT", "es-419", "fr", "de", "it", "zh-Hans", "zh-Hant",
         "ja", "ko", "hi", "id"]
MARK = re.compile(r"<!-- i18n source: ([0-9a-f]{64}) -->")


def read(name):
    return open(os.path.join(ROOT, name), encoding="utf-8").read()


def app_version():
    m = re.search(r'^#define O2N_VERSION "([^"]+)"', read("include/o2n/version.h"), re.M)
    if not m:
        sys.exit("check-readme-translations: no O2N_VERSION in include/o2n/version.h")
    return m.group(1)


def readme_version():
    """The version the README is about: ours, or for a test version the one it names."""
    version = app_version()
    if "-pre" not in version:
        return version
    m = re.search(r"^## What's New in (\S+)$", read("README.md"), re.M)
    return m.group(1) if m else version


def changelog_link(name, version, path="CHANGELOG.md"):
    if "](%s#%s)" % (path, version.lower().replace(".", "")) in read(name):
        return []
    return ["%s: no changelog link for %s" % (name, version)]


def old_faq(version):
    """What in the FAQ page's known issues does not name the version."""
    heading = FAQ_HEADING.format(v=version)
    bad = [] if heading in read(FAQ).split("\n") else ["%s: no heading %r" % (FAQ, heading)]
    return bad + changelog_link(FAQ, version, "../CHANGELOG.md")


def old_versions(name, version):
    """What in this README does not name the version."""
    text = read(name)
    bad = []
    if "[%s](../../releases/latest)" % version not in text:
        bad.append("%s: the latest release is not %s" % (name, version))
    bad += changelog_link(name, version)
    if name == "README.md":
        lines = text.split("\n")
        bad += ["%s: no heading %r" % (name, h.format(v=version)) for h in VERSIONED
                if h.format(v=version) not in lines]
    else:
        whole = re.compile(re.escape(version) + r"(?![.\d]*\d)")
        found = [l for l in text.split("\n") if re.match(r"##+ ", l) and whole.search(l)]
        if len(found) != len(VERSIONED):
            bad.append("%s: %d of %d headings name %s" % (name, len(found), len(VERSIONED), version))
    return bad


def english_sections():
    lines = read("README.md").split("\n")
    sections = [s.format(v=readme_version()) for s in SECTIONS]
    heads = [i for i, l in enumerate(lines) if l.startswith("#")]
    first = min(i for i, l in enumerate(lines) if l in sections)
    parts = ["\n".join(lines[:first])]
    for name in sections:
        if name not in lines:
            sys.exit("check-readme-translations: README.md has no heading %r (update SECTIONS)" % name)
        start = lines.index(name)
        level = len(name) - len(name.lstrip("#"))
        end = next((i for i in heads if i > start and
                    len(lines[i]) - len(lines[i].lstrip("#")) <= level), len(lines))
        parts.append("\n".join(lines[start:end]))
    return "\n\n".join(parts)


def current_hash():
    return hashlib.sha256(english_sections().encode("utf-8")).hexdigest()


def main():
    if sys.argv[1:] == ["--hash"]:
        print(current_hash())
        return 0
    version = readme_version()
    bad = old_versions("README.md", version) + old_faq(version)
    if bad:
        print("check-readme-translations: the English pages are not about %s yet:" % version)
        for b in bad:
            print("  " + b)
        return 1
    want = current_hash()
    for lang in LANGS:
        path = os.path.join(ROOT, "README.%s.md" % lang)
        if not os.path.exists(path):
            bad.append("%s: missing" % os.path.basename(path))
            continue
        m = MARK.search(open(path, encoding="utf-8").read(400))
        if not m:
            bad.append("%s: no i18n source line" % os.path.basename(path))
        elif m.group(1) != want:
            bad.append("%s: made from older English text" % os.path.basename(path))
        bad += old_versions(os.path.basename(path), version)
    extra = sorted(set(glob.glob(os.path.join(ROOT, "README.*.md"))) -
                   {os.path.join(ROOT, "README.%s.md" % l) for l in LANGS})
    bad += ["%s: not in LANGS" % os.path.basename(p) for p in extra]
    if bad:
        print("check-readme-translations: update these with the English README's changes:")
        for b in bad:
            print("  " + b)
        return 1
    print("check-readme-translations: README.md and the FAQ are about %s, %d translations match" % (version, len(LANGS)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
