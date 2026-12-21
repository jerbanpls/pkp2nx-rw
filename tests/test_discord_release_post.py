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
yes = d.build("PKP1.3", BODY, URL, "1", {"pc_required": True, "pc_reason": "The save needs a bigger size, so the title is rebuilt once."})["embeds"][0]["description"]
check("⚠️ **This update needs the PC.** The save needs a bigger size" in yes and "desktop app" in yes, "needs-the-PC line and desktop app step")
check("System > Updates**.\n" not in yes, "the Switch-only step is not shown when the PC is needed")
no = d.build("PKP1.3.1", BODY, URL, "1", {"pc_required": False, "pc_reason": ""})["embeds"][0]["description"]
check("✅ **No PC needed.**" in no and "System > Updates" in no, "no-PC line and the Switch step")
check("PC needed" not in no_lead and "needs the PC" not in no_lead, "no PC line when the update list is missing")
check(d.pc_line({"x": 1}) == "" and d.pc_line(None) == "" and d.pc_line([]) == "", "unreadable update list gives no line")
long_reason = d.build("P", BODY, URL, "1", {"pc_required": True, "pc_reason": "x " * 1000})["embeds"][0]["description"]
check(len(long_reason) <= 4096 and "x x x" in long_reason, "a long reason is cut")
check("@everyone" not in str(p) and "@here" not in str(p), "no mass pings")

print("test_discord_release_post: all passed" if fails == 0 else f"test_discord_release_post: {fails} failed")
sys.exit(1 if fails else 0)
