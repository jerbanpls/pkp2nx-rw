#!/bin/sh
# Host test of the game clock helpers (include/o2n/s2clock.h). Exit 0 = passed.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../../.." && pwd)
out=${TMPDIR:-/tmp}/o2n-s2clock-test; mkdir -p "$out"
cc -Wall -Wextra -O1 -I"$root/include" "$here/test.c" -o "$out/test"
"$out/test"
