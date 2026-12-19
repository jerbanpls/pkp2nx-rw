#!/usr/bin/env bash
# Uses disposable synthetic inputs. Keep failure fixtures for review.
set -euo pipefail
w="$(cd "$(dirname "$0")/.." && pwd)"
p="$w/private/swupd"
m="$w/third_party/monocypher/src"
mkdir -p "$p"
run="$(mktemp -d "$p/native-XXXXXXXX")"
mkdir "$run/card"
python3 -I "$w/tests/update_fixture.py" "$run/card"
for src in "$m/monocypher.c" "$m/optional/monocypher-ed25519.c" "$w/src/common/codec.c" "$w/src/common/util.c" "$w/src/common/sdroot.c"; do
    cc -O2 -I"$m" -I"$w/include" -ffunction-sections -c "$src" -o "$run/$(basename "$src").o"
done
c++ -std=c++17 -Wall -Wextra -O2 -I"$m" -I"$run" -I"$w/include" -I"$w/src/settings" \
    "$w/src/settings/rescue.cpp" "$w/src/settings/update.cpp" "$w/src/settings/update_http.cpp" "$w/tests/switch_update.cpp" \
    "$run"/*.o -Wl,--gc-sections -o "$run/test"
"$run/test" "$run/card/mini" "$run/card"
