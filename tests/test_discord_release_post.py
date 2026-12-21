#!/usr/bin/env python3
"""Tests for scripts/discord_release_post.py."""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "scripts"))
import discord_release_post as d  # noqa: E402

BODY = """You must own the game and supply your own dump. No game data is included.

**Link Play between two Switch consoles, and Building time skip for buildings
that take a day.** Nothing to rebuild: this update installs on the Switch.

### How to update
Back up first.
"""
URL = "https://github.com/jerbanpls/pkp2nx-rw/releases/tag/vPKP1.3.1"
fails = 0


def check(cond, what):
    global fails
    if not cond:
        print("FAIL:", what)
        fails += 1


p = d.build("PKP1.3.1", BODY, URL, "123456789")
c = p["content"]
check(c.startswith("<@&123456789>\n# PKP1.3.1 is out\n"), "starts with the role ping and the heading")
check("**Link Play between two Switch consoles, and Building time skip for buildings that take a day.**" in c, "summary is one line")
check("You must own the game" not in c.split("**How to update**")[0], "the legal line is not used as the summary")
check(f"<{URL}>" in c, "release link is wrapped so no preview appears")
check(len(c) <= 2000, "within the Discord limit")
check(p["allowed_mentions"] == {"parse": [], "roles": ["123456789"]}, "only the Updates role can be pinged")
check(p["flags"] == 4, "link previews are off")

long_body = "**" + ("word " * 600) + "**"
check(len(d.build("PKP9", long_body, URL, "1")["content"]) <= 2000, "a very long lead is cut to the limit")
no_lead = d.build("PKP9", "Only plain text here.", URL, "1")["content"]
check("# PKP9 is out" in no_lead and "**How to update**" in no_lead and len(no_lead) <= 2000, "works without a bold lead")
check("@everyone" not in c and "@here" not in c, "no mass pings")

print("test_discord_release_post: all passed" if fails == 0 else f"test_discord_release_post: {fails} failed")
sys.exit(1 if fails else 0)
