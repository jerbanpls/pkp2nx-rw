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
if [ "$pid" -gt 0 ] 2>/dev/null; then
    n=0
    while kill -0 "$pid" 2>/dev/null && [ $n -lt 240 ]; do sleep 0.5; n=$((n + 1)); done
    if kill -0 "$pid" 2>/dev/null; then say "failed: the app did not close"; exit 1; fi
fi
# Unpacked beside the app, on its drive: the swap is two renames.
tmp=$(mktemp -d "$(dirname "$app")/.pkp2nx-update.XXXXXX") || { say "failed: no folder beside $app"; start; exit 1; }
if ! ditto -x -k "$zip" "$tmp" 2>>"$log" && ! unzip -q "$zip" -d "$tmp" 2>>"$log"; then
    say "failed: cannot unpack $zip"; rm -rf "$tmp"; start; exit 1
fi
new=$(find "$tmp" -maxdepth 2 -type d -name 'PKP2NX.app' | head -n 1)
if [ -z "$new" ]; then say "failed: the download has no PKP2NX.app"; rm -rf "$tmp"; start; exit 1; fi
rm -rf "$app.previous"
if mv "$app" "$app.previous" && mv "$new" "$app"; then
    xattr -dr com.apple.quarantine "$app" 2>/dev/null
    say "updated $app from $zip"; ok=0
else
    say "failed: cannot swap $app"
    if [ -d "$app.previous" ]; then rm -rf "$app"; mv "$app.previous" "$app"; fi
    ok=1
fi
rm -rf "$tmp"
start
exit $ok
