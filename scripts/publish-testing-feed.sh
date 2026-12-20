#!/usr/bin/env bash
# Points the console's test-build feed at a published release.
#
#   scripts/publish-testing-feed.sh vPKP1.2-pre2 [--dry-run]
#
# Consoles with "Test builds" on read pkp2nx-switch-update.json (+ .sig) from
# the fixed pre-release "testing" and download the files from the release the
# manifest names (update.cpp pinnedRelease). This copies the release's own
# signed manifest there, after checking it: signed with the release key in
# games/pokopia/swupd_key.h.in, channel prod, its version is the tag's, and
# the release's PKP2NX.nro and pkp2nx-game.nso are the files it names.
# Nothing is signed here; no key is needed.
set -euo pipefail
tag="${1:-}"
dry="${2:-}"
[[ "$tag" =~ ^vPKP[0-9]+(\.[0-9]+){1,3}(-pre[0-9]+)?$ ]] || { echo "usage: $0 vPKP<version> [--dry-run]" >&2; exit 2; }
[ -z "$dry" ] || [ "$dry" = --dry-run ] || { echo "unknown option $dry" >&2; exit 2; }
w="$(cd "$(dirname "$0")/.." && pwd)"
repo="$(git -C "$w" remote get-url origin | sed -E 's#^(https://github.com/|git@github.com:)##; s#\.git$##')"
[[ "$repo" =~ ^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$ ]] || { echo "origin is not a GitHub repository" >&2; exit 1; }

state="$(gh release view "$tag" -R "$repo" --json isDraft,isPrerelease -q '[.isDraft,.isPrerelease]|map(tostring)|join(" ")')"
[ "${state%% *}" = false ] || { echo "$tag is still a draft: publish it first" >&2; exit 1; }

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
gh release download "$tag" -R "$repo" -D "$tmp" \
    -p pkp2nx-switch-update.json -p pkp2nx-switch-update.json.sig -p PKP2NX.nro -p pkp2nx-game.nso

python3 -I - "$w" "$tmp" "${tag#v}" <<'PY'
import hashlib, json, re, sys
from pathlib import Path
import importlib.util
root, tmp, version = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
spec = importlib.util.spec_from_file_location("builder", root / "scripts/build-switch-update.py")
u = importlib.util.module_from_spec(spec)
spec.loader.exec_module(u)
text = (root / "games/pokopia/swupd_key.h.in").read_text()
m = re.search(r"updateProdKey\[32\] = \{([0-9, ]+)\}", text)
u.require(m and "updateProdReady = true" in text, "No release key in swupd_key.h.in")
pk = bytes(int(x) for x in m.group(1).split(","))
msg = (tmp / u.MANIFEST).read_bytes()
sig = (tmp / (u.MANIFEST + ".sig")).read_bytes()
data = u.verify(u.crypto(), pk, msg, sig, tmp)  # signature, file names, sizes, hashes
u.require(data["channel"] == "prod", "Not a release-channel manifest")
u.require(data["version"] == version, "Manifest is for %s, not %s" % (data["version"], version))
# A release that needs the PC is passed on as it is: the settings app shows its
# "PC needed" message and reason (update_ui.cpp) and installs nothing, so test
# consoles hear about it like everyone else instead of staying on the old build.
print("Checked:", version, "sequence", data["sequence"], "runtime build", data["runtime_build_id"],
      "(needs the PC: consoles show the reason, install nothing)" if data["pc_required"] else "")
PY

if ! gh release view testing -R "$repo" >/dev/null 2>&1; then
    commit="$(gh api "repos/$repo/commits/$tag" -q .sha)"
    if [ -n "$dry" ]; then
        echo "Would create the pre-release 'testing' at $commit"
    else
        gh release create testing -R "$repo" --prerelease --target "$commit" \
            --title "Test build feed (not a download)" \
            --notes "Holds the signed update description that PKP2NX settings reads when Test builds is on. Download test builds from their own release pages."
    fi
fi
if [ -n "$dry" ]; then
    echo "Would upload pkp2nx-switch-update.json and .sig of $tag to the release 'testing' of $repo"
else
    gh release upload testing -R "$repo" --clobber "$tmp/pkp2nx-switch-update.json" "$tmp/pkp2nx-switch-update.json.sig"
    echo "Test-build feed now offers ${tag#v}"
fi
