#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Does an AppImage work for somebody who has nothing installed?
# usage: scripts/test-appimage.sh <PKP2NX-x86_64.AppImage>
#
# Unpacks it, does what the app does at its first start, in a new home folder
# and with next to no programs in reach (no Python, no .NET, no devkitPro), and
# then tries what was installed: the engine's own list of checks, the extractor's
# Python packages, the translator, the compiler, and everybody's libraries.
# The window is not opened. That is for a person to try (docs/gui.md, "AppImage").
set -euo pipefail

appimage=$(readlink -f "${1:?usage: $0 <AppImage>}")
room=$(mktemp -d)
trap 'rm -rf -- "${room:?}"' EXIT
cd "$room"

fail() {
    echo "test-appimage: $*" >&2
    exit 1
}
all_there() { # <folder> <what to say before the name> <files...>
    local folder=$1 say=$2 file
    shift 2
    for file in "$@"; do
        [ -e "$folder/$file" ] || fail "$say$file"
    done
}
libraries_found() { # <program>; something that is no program is fine
    local list
    list=$(ldd "$1" 2>/dev/null) || return 0
    case "$list" in
        *"not found"*) echo "$list" >&2; return 1 ;;
    esac
}

# --- what is in it ---

"$appimage" --appimage-extract >/dev/null || fail "the AppImage does not unpack"
unpacked=$room/squashfs-root
app=$unpacked/usr/bin
payload=$unpacked/usr/share/ounce2nx/payload
all_there "$unpacked" "missing: " AppRun pkp2nx.desktop
all_there "$app" "missing: usr/bin/" pkp2nx-gui engine/o2n_fetch.py
all_there "$app/resources/licenses" "missing licence text: " \
    README.txt PKP2NX-GPLv3.txt Ounce2NX.txt borealis-NOTICE.txt SDL2.txt \
    SDL2-wayland-protocols.txt lz4-library.txt libfuse.txt \
    python/LICENSE.cpython.txt python/LICENSE.openssl-3.txt
all_there "$unpacked/usr/share/ounce2nx" "missing: usr/share/ounce2nx/" payload/payload.json \
    source/README.txt source/fuse-3.15.0.tar.xz source/type2-runtime-20251108.tar.gz
unwanted=$(find "$payload/python" -name '_dbm*' -o -name '_tkinter*' -o -name 'libtcl*')
[ -z "$unwanted" ] || fail "the bundled Python still holds dbm or tkinter: $unwanted"
libraries_found "$app/pkp2nx-gui" || fail "the app needs a library this system lacks"

# --- the first start ---

mkdir programs home
for program in sh bash env cat head grep sed uname dirname readlink mktemp rm ldd; do
    if found=$(command -v "$program"); then ln -s "$found" "programs/$program"; fi
done
export PATH=$room/programs HOME=$room/home
export XDG_CONFIG_HOME=$HOME/.config XDG_DATA_HOME=$HOME/.local/share
unset PYTHONHOME PYTHONPATH DOTNET_ROOT

carried=$payload/python/bin/python3
"$carried" -I -X utf8 "$app/engine/o2n_fetch.py" bundled "$payload" "$XDG_DATA_HOME/ounce2nx" \
    >installed.jsonl || {
    cat installed.jsonl >&2
    fail "the payload does not install"
}
# It answers in lines of JSON; the one of the kind "result" has the folders.
answer() { # <key>
    "$carried" -I -c 'import json, sys
for line in open("installed.jsonl", encoding="utf-8"):
    message = json.loads(line)
    if message["t"] == "result":
        print(message["data"][sys.argv[1]])' "$1"
}
checkout=$(answer dir)
python=$(answer python)
[ -x "$python" ] && [ -d "$checkout" ] || fail "no checkout or Python after the install"
case "$checkout:$python" in
    *squashfs-root*) fail "the install points into the AppImage" ;;
esac

# --- what was installed ---

all_there "$checkout" "missing after the install: " scripts/o2n_payload.py tools/logdrop/logdrop.py \
    external/bin/o2n-lsfg-prep external/bin/o2n-lsfg-verify \
    build/PKP2NX-Rescue.nro build/switch-files.json
all_there "$checkout/build/licenses" "the toolkit lacks build/licenses/" README.txt \
    libnx.txt newlib.txt libvpx-PATENTS.txt Monocypher.txt lsfg-deko3d-GPLv3.txt lsfg-uam.txt \
    SPIRV-Cross.txt DXVK-dxbc.txt Vulkan-Headers.txt \
    hacBrewPack.txt mbedtls.txt switch-tools.txt uam.txt Ryujinx.txt MsgPack-Cli.txt dotnet.txt

# Without a console and a game some checks fail; so its exit status says nothing.
"$python" -I -X utf8 "$checkout/tools/engine/o2n_engine.py" --repo "$checkout" doctor >doctor.jsonl || true
"$python" -I - <<'EOF' || fail "doctor"
import json, sys
found = {}
for line in open("doctor.jsonl", encoding="utf-8"):
    message = json.loads(line)
    if message["t"] == "result":
        found = {check["id"]: (check["status"], check.get("detail", "")) for check in message["data"]["checks"]}
for name, (status, detail) in sorted(found.items()):
    print("  %-14s %-8s %s" % (name, status, detail[:90]))
wrong = ["%s: %s (%s)" % (name, *found.get(name, (None, None))) for name in (
    "python", "runtime", "settings_app", "hacbrewpack", "switch_tools", "shader_tools", "shader_python")
    if found.get(name, ("",))[0] != "ok"]
if found.get("dotnet") != ("ok", "bundled"):
    wrong.append("dotnet: %s (%s), not bundled" % found.get("dotnet", (None, None)))
sys.exit("not ready: " + "; ".join(wrong) if wrong else 0)
EOF

"$python" -I -c 'import lz4.block; from backports import zstd' ||
    fail "the extractor's packages do not import"
"$checkout/external/xlate/o2n_xlate" selftest >/dev/null || fail "the translator's self-test"

uam=$checkout/external/bin/o2n-uam
cat >double.comp <<'EOF'
#version 460
layout(local_size_x = 8) in;
layout(std430, binding = 0) buffer Numbers { uint number[]; };
void main() { number[gl_GlobalInvocationID.x] += number[gl_GlobalInvocationID.x]; }
EOF
"$uam" -s comp -o double.dksh double.comp >/dev/null ||
    fail "the compiler cannot compile a small shader"
[ -s double.dksh ] || fail "the compiler wrote nothing"
# Shader packs go by the compiler's source id, and changes.json tells them what
# each one changed. This compiler has to be the last in that list.
newest=$("$python" -I -c 'import json, sys
print(json.load(open(sys.argv[1], encoding="utf-8"))["changes"][-1]["id"])' \
    "$checkout/tools/shaders/uam/changes.json") ||
    fail "changes.json does not tell its newest source id"
its_id=$("$uam" --o2n-id) || true
[ "$its_id" = "$newest" ] ||
    fail "the compiler prints source id '$its_id', changes.json's newest is $newest"

for file in "$checkout"/external/bin/* "$checkout"/external/xlate/{o2n_xlate,*.so}; do
    libraries_found "$file" || fail "$file needs a library this system lacks"
done
system=$(. /etc/os-release 2>/dev/null; echo "${PRETTY_NAME:-this system}")
echo "test-appimage: ok ($system)"
