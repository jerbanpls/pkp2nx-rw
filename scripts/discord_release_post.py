#!/usr/bin/env python3
"""Builds the Discord announcement for a published release.

    discord_release_post.py <release.json> <updates-role-id> > payload.json

release.json is `gh release view <tag> --json name,body,url`. The payload is the
JSON body for a Discord webhook: a short post in Discord formatting that pings the
opt-in Updates role (and nobody else), with the release notes' bold lead as the
summary and links to the full notes. Discord allows 2000 characters per message.
"""
import json
import re
import sys

LIMIT = 2000
HELP_URL = "https://pkp2nx.com/help"


def summary(body):
    """The first paragraph that starts in bold (the release notes' lead), on one line."""
    for para in re.split(r"\n\s*\n", body or ""):
        para = para.strip()
        if para.startswith("**"):
            return " ".join(para.split())
    return ""


def build(name, body, url, role_id):
    lead = summary(body)
    head = f"<@&{role_id}>\n# {name} is out\n"
    tail = (
        "\n\n**How to update**\n"
        "- Back up your save with **JKSV** first.\n"
        "- On the Switch, open the PKP2NX app, then **System > Updates**.\n"
        "- If the release notes say the update needs the PC, follow the steps there.\n"
        "\n**Links**\n"
        f"- Release notes: <{url}>\n"
        f"- Help and guides: <{HELP_URL}>\n"
        "\n-# You need your own legally obtained copy of the game. No game data is included."
    )
    room = LIMIT - len(head) - len(tail) - 1
    if len(lead) > room:
        lead = lead[: max(room - 1, 0)].rstrip() + "…"
    content = head + lead + tail if lead else head.rstrip("\n") + tail
    return {
        "content": content,
        "flags": 4,  # no link previews
        "allowed_mentions": {"parse": [], "roles": [str(role_id)]},  # the Updates role only
    }


def main():
    rel = json.load(open(sys.argv[1], encoding="utf-8"))
    role_id = sys.argv[2].strip()
    if not role_id.isdigit():
        sys.exit("discord_release_post: the role id must be digits")
    print(json.dumps(build(rel["name"] or rel.get("tagName", "A new release"), rel.get("body", ""), rel["url"], role_id)))


if __name__ == "__main__":
    main()
