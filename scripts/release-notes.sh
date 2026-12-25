#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# The text of a release on GitHub: what CHANGELOG.md lists for the version, and
# which file is for whom.
# usage: scripts/release-notes.sh <version>, with or without a v in front
set -euo pipefail
version="${1:?usage: scripts/release-notes.sh <version>}"
version="${version#v}"
# The lines between "## <version>" and the next "## ", without empty ones at
# either end. Nothing there: no release.
awk -v heading="## $version" '
    /^## / { inside = ($0 == heading && !seen); seen = seen || inside; next }
    !inside { next }
    /[^ \t\r]/ { printf "%s%s\n", (any ? gap : ""), $0; any = 1; gap = ""; next }
    { gap = gap $0 "\n" }
    END { exit !any }' "$(dirname "$0")/../CHANGELOG.md" || {
    echo "release-notes: CHANGELOG.md has no list for $version" >&2
    exit 1
}
echo
cat <<'EOF'
### How do I update?

From PKP1.2 on, the Switch side updates itself: open the PKP2NX app in the
homebrew menu, then **System → Updates**. **Undo last update** puts the
previous files back until you press **Keep this update**. Coming from PKP1.1,
install PKP1.2 or newer once with the desktop app. When a release's notes
above say it needs the PC (as PKP1.3 does), follow those steps instead. Source code and every
release stay here on GitHub for anyone who prefers updating by hand.

### Which file do I need?

Only one: the desktop app for your computer. It copies the Switch files to
your console for you.

| File | What it is | Who it is for |
| --- | --- | --- |
| `PKP2NX-windows-x86_64.zip` | The desktop app for Windows (64-bit). Unzip it to a short path such as `C:\PKP2NX` and run `bin\pkp2nx-gui.exe`. | Windows: start here. |
| `PKP2NX-x86_64.AppImage` | The desktop app for Linux (x86-64). It also runs in WSL2 on Windows. | Linux, and Windows users for whom the Windows app does not work. |
| `PKP2NX-macos-arm64.zip` | The desktop app for Macs with Apple silicon. It can be added a little after the other files, when GitHub has no Mac build machine free. | Mac. |
| `PKP2NX.nro`, `pkp2nx-game.nso` | The Switch files: the PKP2NX settings app and the game's runtime. | Nobody needs to download these: the desktop app copies them and the console's Updates page downloads them. |
| `pkp2nx-switch-update.json`, `pkp2nx-switch-update.json.sig` | The signed list of Switch files that the console's Updates page checks. | Used by the console on its own. |
| `pkp2nx-toolkit-linux-x86_64.zip`, `pkp2nx-toolkit-windows-x86_64.zip`, `pkp2nx-toolkit-macos-arm64.zip` | The command-line tools without the window, and their licences. | Scripting or building the app yourself. Not needed with the desktop app. |
| `SHA256SUMS` | The checksum of every file. | Checking a download. |
| `SHA256SUMS.sig` | The signature of `SHA256SUMS`, made with PKP2NX's key. | Used by the desktop app when it updates itself. |
| `hacbrewpack-source-*.zip` | The source of hacBrewPack (GPL-2.0), which the app includes. | Provided for its licence. Not needed to use PKP2NX. |
EOF
