#!/usr/bin/env bash
# Tests for scripts/check-public-messages.sh: wording that must be flagged in a
# commit message or pull request text, and ordinary wording that must pass.
set -u
cd "$(dirname "$0")/.."
chk=scripts/check-public-messages.sh
fails=0
must_flag() { if printf '%s\n' "$1" | $chk >/dev/null; then echo "NOT FLAGGED: $1"; fails=$((fails+1)); fi; }
must_pass() { if out=$(printf '%s\n' "$1" | $chk); then :; else echo "WRONGLY FLAGGED: $1  -> $out"; fails=$((fails+1)); fi; }

# Real wording that slipped into public history before the check was this wide.
must_flag "Max friendship: only creatures loaded nearby

Owner decision, 2026-12-20: no raw writes of the points."
must_flag "Testing tab after the Lite test: weather names

Owner's Lite test (2026-12-20): kWeatherId followed every id."
must_flag "WIP (unfinished, unreviewed, not built): cheats round 2; worker stopped by the owner"
must_flag "Unlock all recipes: only recipes the game has (owner)"
must_flag "Testing tab: add only real items; Use now rows flicker less (owner)"
must_flag "Longer days: a Testing slider

Owner, 2026-12-20: a Testing tab row, Game's own then 1.5x / 2x / 3x."
must_flag "Settings: a Testing tab for the round 2 mods and cheats (owner)"
# Other ways private process text leaks.
must_flag "Fix crash

Co-Authored-By: Some Tool <tool@example.com>"
must_flag "Generated with a coding tool"
must_flag "Fix crash 🤖"
must_flag "Reviewed with Clau""de"
must_flag "Draft by Codex"
must_flag "Kimi mission 4 report"
must_flag "Notes in private/notes/plan.md"
must_flag "See HAND""OFF.md"
must_flag "Tidy: the lead handed this off, handoff done"
# Ordinary wording that must not be flagged.
must_pass "Saves: trim reads only on real files, guard against stale sizes"
must_pass "Building time skip: any build length, not only under a day (#13)"
must_pass "README in 12 languages, kept in step with the English text (#12)"
must_pass "Local wireless: use the title's own ID when the game's is not listed (#14)"
must_pass "Fix: permission denied when the SD card is read-only"
must_pass "Fix operator<< for the log line"
must_pass "Use a worker thread pool for the shader build; worker threads exit on quit"
must_pass "Check the file owner id of the save before writing; ownership stays the same"
must_pass "Merge pull request #17 from jerban""pls/feat/discord

Community: Discord notice in the apps and README (for PKP1.3.2)"
[ "$fails" -eq 0 ] && echo "test_public_messages: all passed" || { echo "test_public_messages: $fails failed"; exit 1; }
