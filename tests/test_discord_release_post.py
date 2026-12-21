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
e = p["embeds"][0]
check(p["content"] == "<@&123456789>", "the message text is only the role ping")
check(e["title"] == "🎉 PKP1.3.1 is out" and e["url"] == URL, "title and link")
check(e["description"].startswith("**Link Play between two Switch consoles, and Building time skip for buildings that take a day.**"), "summary is one line and comes first")
check("You must own the game" not in e["description"], "the legal line is not used as the summary")
check("### 📦 How to update" in e["description"] and f"[Release notes]({URL})" in e["description"], "update steps and links")
check(len(e["description"]) <= 4096, "within the embed limit")
check(p["allowed_mentions"] == {"parse": [], "roles": ["123456789"]}, "only the Updates role can be pinged")

long_body = "**" + ("word " * 1500) + "**"
check(len(d.build("PKP9", long_body, URL, "1")["embeds"][0]["description"]) <= 4096, "a very long lead is cut to the limit")
no_lead = d.build("PKP9", "Only plain text here.", URL, "1")["embeds"][0]["description"]
check(no_lead.startswith("### 📦 How to update") and len(no_lead) <= 4096, "works without a bold lead")
check("@everyone" not in str(p) and "@here" not in str(p), "no mass pings")

print("test_discord_release_post: all passed" if fails == 0 else f"test_discord_release_post: {fails} failed")
sys.exit(1 if fails else 0)
