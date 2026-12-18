#!/usr/bin/env bash
# Pins (or checks) a runtime shader whose uam output differs between builds
# (app/Makefile, PINNED). Compiles it N times with devkitPro's uam and lists
# the forms it comes out in.
#   scripts/pin-shaders.sh --check NAME   fails unless the pinned form is one
#                                         of them and the source's hash
#                                         matches the pinned one
#   scripts/pin-shaders.sh NAME           pins the pinned form again when uam
#                                         still makes it, else the form seen
#                                         most often, with the source's hash
# NAME is the shader's file name without .glsl (selftest_fsh). Needs
# devkitPro's uam (the devkitPro container has it). A newly pinned form must
# be checked on the console (the runtime's graphics self-test).
set -euo pipefail
check=0
if [ "${1:-}" = "--check" ]; then
  check=1
  shift
fi
name=${1:?usage: scripts/pin-shaders.sh [--check] NAME}
runs=${O2N_PIN_RUNS:-16}
cd "$(dirname "$0")/.."
src=src/runtime/shaders/$name.glsl
pin=src/runtime/shaders/pinned
test -f "$src" || { echo "no $src" >&2; exit 2; }
case $name in
  *_vsh) st=vert ;;
  *_gsh) st=geom ;;
  *_csh) st=comp ;;
  *) st=frag ;;
esac
uam=${DEVKITPRO:-/opt/devkitpro}/tools/bin/uam
work=$(mktemp -d)
cleanup() { find "$work" -maxdepth 1 -type f -delete; rmdir "$work"; }
trap cleanup EXIT
for i in $(seq 1 "$runs"); do
  "$uam" -s "$st" -o "$work/out.dksh" "$src"
  h=$(sha256sum "$work/out.dksh" | cut -d' ' -f1)
  cp "$work/out.dksh" "$work/$h.dksh"
  echo "$h"
done | sort | uniq -c | sort -rn > "$work/forms"
echo "$name: $(wc -l < "$work/forms") form(s) in $runs builds:"
sed 's/^/  /' "$work/forms"
have=""
if [ -f "$pin/$name.dksh" ]; then
  have=$(sha256sum "$pin/$name.dksh" | cut -d' ' -f1)
fi
now=$(sha256sum "$src" | cut -d' ' -f1)
if [ $check = 1 ]; then
  if [ -z "$have" ] || ! grep -q " $have\$" "$work/forms"; then
    echo "FAIL: the pinned $name.dksh is not a form uam makes from $src" >&2
    exit 1
  fi
  if [ "$now" != "$(cat "$pin/$name.glsl.sha256")" ]; then
    echo "FAIL: $src changed since it was pinned" >&2
    exit 1
  fi
  echo "PIN_CHECK_PASS $name"
  exit 0
fi
pick=$(awk 'NR==1{print $2}' "$work/forms")
if [ -n "$have" ] && grep -q " $have\$" "$work/forms"; then
  pick=$have
fi
mkdir -p "$pin"
cp "$work/$pick.dksh" "$pin/$name.dksh"
echo "$now" > "$pin/$name.glsl.sha256"
echo "pinned $name: $pick (check it on the console if it changed)"
