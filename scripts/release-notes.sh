#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# The text of a release on GitHub: what CHANGELOG.md lists for the version, and
# which file is for whom.
# usage: scripts/release-notes.sh <version>, with or without a v in front
set -euo pipefail
version="${1:?usage: scripts/release-notes.sh <version>}"
version="${version#v}"
# The repository, as owner/name: GitHub says it in a run, at home the remote does.
repo="${GITHUB_REPOSITORY:-$(git -C "$(dirname "$0")" remote get-url origin 2>/dev/null |
    sed -E 's#^(https://github.com/|git@github.com:)##; s#\.git$##' || true)}"
# The lines between "## <version>" and the next "## ", without empty ones at
# either end. Nothing there: no release. A wrapped line goes back to the one
# before: GitHub shows a new line in a release as a new line.
# A link to a file or another release of ours gets its full address: a release
# page is not in the folder that CHANGELOG.md is in.
awk -v heading="## $version" -v docs="](https://github.com/$repo/blob/main/docs/" \
    -v releases="](https://github.com/$repo/releases/" '
    /^## / { inside = ($0 == heading && !seen); seen = seen || inside; next }
    !inside { next }
    /^ *```/ { code = !code; fence = 1 }
    /[^ \t\r]/ {
        text = $0
        if (!code && !fence) {
            gsub(/\]\(docs\//, docs, text)
            gsub(/\]\(\.\.\/\.\.\/releases\//, releases, text)
        }
        if (any && gap == "\n" && !code && !fence && !held && text !~ /^ *([-*+] |[0-9]+[.)] |[>|#])/) {
            sub(/^ +/, "", text); gap = " "
        }
        printf "%s%s", (any ? gap : ""), text
        any = 1; gap = "\n"; held = code || fence || text ~ /^ *[#|]/; fence = 0; next
    }
    { gap = gap $0 "\n" }
    END { if (any) print ""; exit !any }' "$(dirname "$0")/../CHANGELOG.md" || {
    echo "release-notes: CHANGELOG.md has no list for $version" >&2
    exit 1
}
echo
cat <<'EOF'
### Which File Do I Need?

You need only one file: the desktop app for your computer. It copies the Switch files to your console for you.

| File | What It Is | Who It Is For |
| --- | --- | --- |
| `PKP2NX-windows-x86_64.zip` | The desktop app for Windows (64-bit). Extract it to a short path such as `C:\PKP2NX`, then run `bin\pkp2nx-gui.exe`. | Windows users |
| `PKP2NX-x86_64.AppImage` | The desktop app for Linux (x86-64). It also runs in WSL2 on Windows. | Linux users, and Windows users who cannot run the Windows app |
| `PKP2NX-macos-arm64.zip` | The desktop app for Macs with Apple silicon. It may be added shortly after the other files. | Mac users |
| `PKP2NX-android-arm64.apk` | The phone app (beta). It builds the shader pack from your own dump on an Android phone. | Players with Android 11 or newer who do not want to build the pack on a computer |
| `PKP2NX.nro`, `pkp2nx-game.nso` | The Switch files: the PKP2NX app and the game's runtime. | No download needed. The desktop app and the console's Updates page get them for you. |
| `pkp2nx-switch-update.json`, `pkp2nx-switch-update.json.sig` | The signed list of Switch files. | Used automatically by the console's Updates page |
| `pkp2nx-toolkit-linux-x86_64.zip`, `pkp2nx-toolkit-windows-x86_64.zip`, `pkp2nx-toolkit-macos-arm64.zip` | The command-line tools and their licenses. | Advanced users who write scripts or build the app themselves |
| `SHA256SUMS` | The checksum of every file. | Anyone who wants to verify a download |
| `SHA256SUMS.sig` | The signature of `SHA256SUMS`, made with PKP2NX's key. | Used automatically by the desktop app when it updates |
| `hacbrewpack-source-*.zip` | The source code of hacBrewPack (GPL-2.0), which is included in the app. | Provided for its license. Not needed to use PKP2NX. |
EOF
