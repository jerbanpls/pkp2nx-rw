#!/bin/sh
# Host test of the island time reply parser (src/runtime/net_http_parse.c). Exit 0 = all checks passed.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../../.." && pwd)
out=${TMPDIR:-/tmp}/o2n-net-http-test; mkdir -p "$out"
cc -Wall -Wextra -O1 -I"$root/include" "$here/test.c" "$root/src/runtime/net_http_parse.c" -o "$out/test"
"$out/test"
