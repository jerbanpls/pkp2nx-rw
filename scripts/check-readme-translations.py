#!/usr/bin/env python3
"""Checks that every README translation (README.<lang>.md) was made from the
English README's current player sections.

Each translation starts with a line
    <!-- i18n source: <sha256 of the English sections> -->
naming the English text it translates. When a translated section of README.md
changes, the hash changes and this check fails until each translation carries
the change and its new hash.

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
# text before the first of them. Rename here when a heading is renamed (as
# "Updating to PKP1.3" will be for a later version).
SECTIONS = ["## Website", "## What's new in PKP1.3.2", "## Updating to PKP1.3", "## What's new in PKP1.3",
            "### What you need", "### Quick start", "## FAQ", "## Legal"]
LANGS = ["pt-BR", "pt-PT", "es-419", "fr", "de", "it", "zh-Hans", "zh-Hant",
         "ja", "ko", "hi", "id"]
MARK = re.compile(r"<!-- i18n source: ([0-9a-f]{64}) -->")


def english_sections():
    lines = open(os.path.join(ROOT, "README.md"), encoding="utf-8").read().split("\n")
    heads = [i for i, l in enumerate(lines) if l.startswith("#")]
    first = min(i for i, l in enumerate(lines) if l in SECTIONS)
    parts = ["\n".join(lines[:first])]
    for name in SECTIONS:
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
    want = current_hash()
    if sys.argv[1:] == ["--hash"]:
        print(want)
        return 0
    bad = []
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
    extra = sorted(set(glob.glob(os.path.join(ROOT, "README.*.md"))) -
                   {os.path.join(ROOT, "README.%s.md" % l) for l in LANGS})
    bad += ["%s: not in LANGS" % os.path.basename(p) for p in extra]
    if bad:
        print("check-readme-translations: update these with the English README's changes:")
        for b in bad:
            print("  " + b)
        return 1
    print("check-readme-translations: %d translations match the English text" % len(LANGS))
    return 0


if __name__ == "__main__":
    sys.exit(main())
