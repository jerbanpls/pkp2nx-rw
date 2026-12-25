#!/bin/sh
# Installs a downloaded PKP2NX macOS zip over the app bundle, after the app
# has closed (the desktop app starts this and quits). The zip was checked by
# the app first (o2n_fetch.py app-update: signed SHA256SUMS). The old bundle
# stays as <bundle>.previous; a failure puts it back. Then the app starts
# again, unless NO_START=1 (tests).
# usage: apply-update.sh <app pid> <zip> <PKP2NX.app>
pid=$1 zip=$2 app=$3
log="${TMPDIR:-/tmp}/pkp2nx-update.log"
say() { printf '%s %s\n' "$(date '+%Y-%m-%dT%H:%M:%S')" "$*" >> "$log"; }
start() { [ "${NO_START:-}" = 1 ] || open "$app"; }
# Says why in the log and in a window: the app has closed, so nothing else tells.
fail() {
    say "failed: $1"
    [ "${NO_START:-}" = 1 ] && return
    osascript -e 'on run argv' -e 'display dialog (item 1 of argv) with title "PKP2NX update" buttons {"OK"} default button 1 with icon caution' -e 'end run' \
        "The update did not install, and the app was left as it was ($1). Download the new version by hand from the release page. Details: $log" >/dev/null 2>&1
}
if [ "$pid" -gt 0 ] 2>/dev/null; then
    n=0
    while kill -0 "$pid" 2>/dev/null && [ $n -lt 240 ]; do sleep 0.5; n=$((n + 1)); done
    if kill -0 "$pid" 2>/dev/null; then fail "the app did not close"; exit 1; fi
fi
# Unpacked beside the app, on its drive: the swap is two renames.
tmp=$(mktemp -d "$(dirname "$app")/.pkp2nx-update.XXXXXX") || { fail "no folder can be made beside $app"; start; exit 1; }
if ! ditto -x -k "$zip" "$tmp" 2>>"$log" && ! unzip -q "$zip" -d "$tmp" 2>>"$log"; then
    rm -rf "$tmp"; fail "cannot unpack $zip"; start; exit 1
fi
new=$(find "$tmp" -maxdepth 2 -type d -name 'PKP2NX.app' | head -n 1)
if [ -z "$new" ]; then rm -rf "$tmp"; fail "the download has no PKP2NX.app"; start; exit 1; fi
rm -rf "$app.previous"
if mv "$app" "$app.previous" && mv "$new" "$app"; then
    xattr -dr com.apple.quarantine "$app" 2>/dev/null
    say "updated $app from $zip"; ok=0
    # The app's own copy of the download, which it put beside this script.
    if [ "$(dirname "$zip")" = "$(dirname "$0")" ]; then rm -f "$zip"; fi
else
    if [ -d "$app.previous" ]; then rm -rf "$app"; mv "$app.previous" "$app"; fi
    fail "cannot swap $app"
    ok=1
fi
rm -rf "$tmp"
start
exit $ok
