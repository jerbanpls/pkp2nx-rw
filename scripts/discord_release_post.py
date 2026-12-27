#!/usr/bin/env python3
"""Builds the Discord announcement for a published release.

    discord_release_post.py <release.json> <updates-role-id> [pkp2nx-switch-update.json] > payload.json

release.json is `gh release view <tag> --json name,body,url`. The payload is the
JSON body for a Discord webhook: a short post in Discord formatting that pings the
opt-in Updates role (and nobody else), with the release notes' bold lead as the
summary and links to the full notes. The post is one Discord embed.
"""
import json
import re
import sys

EMBED_LIMIT = 4096  # an embed description may hold 4096 characters
HELP_URL = "https://pkp2nx.com/help"


def summary(body):
    """The first paragraph that starts in bold (the release notes' lead), on one line."""
    for para in re.split(r"\n\s*\n", body or ""):
        para = para.strip()
        if para.startswith("**"):
            return " ".join(para.split())
    return ""


def pc_line(meta):
    """One bold line saying whether this update needs the PC, from the release's signed update list
    (pc_required and pc_reason). Empty when the list is missing or unreadable, so the post never guesses."""
    if not isinstance(meta, dict) or "pc_required" not in meta:
        return ""
    if meta["pc_required"]:
        reason = " ".join(str(meta.get("pc_reason") or "").split())[:300]
        return "⚠️ **This update needs the PC.**" + (f" {reason}" if reason else "")
    return "✅ **No PC needed.** Update from the previous release on the Switch alone."


def build(name, body, url, role_id, meta=None):
    lead = summary(body)
    line = pc_line(meta)
    needs_pc = isinstance(meta, dict) and bool(meta.get("pc_required"))
    where = ("- Start the desktop app and accept its update, then follow the steps in the release notes. "
             "The Switch's own Updates page will say it needs the PC.\n") if needs_pc else \
            "- On the Switch, open the PKP2NX app, then go to **App Settings > Updates** (**This App > Updates** in PKP1.4, **System > Updates** before that).\n"
    steps = (
        "### 📦 How to update\n"
        + (line + "\n" if line else "")
        + "- Back up your save with **JKSV** first.\n"
        + where
        + "- Coming from an older version than the previous release? Read the release notes first.\n"
        "\n### 🔗 Links\n"
        f"- [Release notes]({url})\n"
        f"- [Help and guides]({HELP_URL})"
    )
    footer = "You need your own legally obtained copy of the game. No game data is included."
    room = EMBED_LIMIT - len(steps) - len(footer) - 4
    if len(lead) > room:
        lead = lead[: max(room - 1, 0)].rstrip() + "…"
    embed = {
        "title": f"🎉 {name} is out",
        "url": url,
        "description": (lead + "\n\n" if lead else "") + steps,
        "color": 0x5FBF72,
        "footer": {"text": footer},
    }
    return {
        "content": f"<@&{role_id}>",  # a ping only works in the message text, not inside an embed
        "embeds": [embed],
        "allowed_mentions": {"parse": [], "roles": [str(role_id)]},  # the Updates role only
    }


def main():
    rel = json.load(open(sys.argv[1], encoding="utf-8"))
    role_id = sys.argv[2].strip()
    if not role_id.isdigit():
        sys.exit("discord_release_post: the role id must be digits")
    meta = None
    if len(sys.argv) > 3:
        try:
            meta = json.load(open(sys.argv[3], encoding="utf-8"))
        except (OSError, ValueError):
            meta = None  # no update list: the post simply has no PC line
    print(json.dumps(build(rel["name"] or rel.get("tagName", "A new release"), rel.get("body", ""), rel["url"], role_id, meta)))


if __name__ == "__main__":
    main()
