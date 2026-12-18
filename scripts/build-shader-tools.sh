#!/usr/bin/env bash
# Build the offline shader tools under external/ (never part of the
# repository):
#   external/bin/o2n-uam      uam (devkitPro, MIT) at a pinned commit with
#                             tools/shaders/uam/o2n-uam.patch applied
#   external/xlate/           the translator front end (tools/shaders/xlate)
#                             with the vendored Ryujinx shader library
#   external/shader-venv/     Python with lz4 for the shader extractor
# Needs git, meson, ninja, bison, flex, a C++ compiler, Python 3 with mako, and the .NET 10
# SDK. A part is rebuilt when its sources changed since it was built (a stamp
# beside each output); pass --force to rebuild everything. --uam-only builds
# uam alone (the runtime's build compiles its upscaler shaders with it;
# needs no .NET).
#
# O2N_XLATE_SELF_CONTAINED=1 publishes the translator with the .NET runtime
# beside it (external/xlate/o2n_xlate runs on its own, with the runtime's
# licence texts in external/xlate/licenses/): the prebuilt tools and the
# AppImage carry that one, so a user needs no .NET.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

UAM_URL=https://github.com/devkitPro/uam
UAM_COMMIT=5a5afc2bae8b55409ab36ba45be63fcb73f68993
UAM_SRC="$ROOT/external/uam-src"
EXE=""
UAM_BUILD=build
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        EXE=.exe
        UAM_BUILD=build-windows
        ;;
esac
UAM_BIN="$ROOT/external/bin/o2n-uam$EXE"
PATCH=tools/shaders/uam/o2n-uam.patch
XLATE_OUT="$ROOT/external/xlate"
VENV="$ROOT/external/shader-venv"
FORCE=0
UAM_ONLY=0
for a in "$@"; do
    case "$a" in
        --force) FORCE=1 ;;
        --uam-only) UAM_ONLY=1 ;;
        *) echo "usage: $0 [--force] [--uam-only]" >&2; exit 2 ;;
    esac
done

fail() {
    echo "shader-tools: $*" >&2
    exit 1
}

need() {
    command -v "$1" >/dev/null 2>&1 || fail "$1 is required ($2)"
}

mkdir -p "$ROOT/external/bin"
if [ "$(uname -s)" = Darwin ]; then
    export MACOSX_DEPLOYMENT_TARGET=13.0
fi

if command -v sha256sum >/dev/null 2>&1; then
    SHA256=(sha256sum)
elif command -v shasum >/dev/null 2>&1; then
    SHA256=(shasum -a 256)
else
    fail "sha256sum or shasum is required"
fi

# A hash of the files a part is built from, with the same format on every host.
stamp_of() {
    { echo "$UAM_COMMIT"; find "$@" -type f -not -path '*/bin/*' -not -path '*/obj/*' \
          -not -name '*.pyc' -print0 | sort -z | xargs -0 "${SHA256[@]}" | sed "s|$ROOT/||; s/ \*/  /"; } |
        "${SHA256[@]}" | cut -c1-16
}
stale() { # <output> <stamp file> <stamp>
    [ "$FORCE" = 1 ] || [ ! -e "$1" ] || [ "$(cat "$2" 2>/dev/null)" != "$3" ]
}
UAM_STAMP=$(stamp_of "$PATCH")

# --- uam ---------------------------------------------------------------------
if stale "$UAM_BIN" "$UAM_BIN.stamp" "$UAM_STAMP"; then
    need git "to fetch uam"
    need meson "to build uam"
    need ninja "to build uam"
    need c++ "to build uam"
    need bison "to build uam"
    need flex "to build uam"
    python3 -c 'import mako' 2>/dev/null || fail "Python's mako module is required to build uam"
    if [ ! -d "$UAM_SRC/.git" ]; then
        echo "shader-tools: cloning uam into external/uam-src"
        git clone --quiet "$UAM_URL" "$UAM_SRC"
    fi
    git -C "$UAM_SRC" fetch --quiet origin
    git -C "$UAM_SRC" checkout --quiet --force "$UAM_COMMIT"
    git -C "$UAM_SRC" clean --quiet -fdx -e build -e build-windows
    git -C "$UAM_SRC" apply "$ROOT/$PATCH"
    # uam --o2n-id prints this source identity (not tracked: git clean
    # removes it with every build, and git diff of the patch leaves it out).
    printf '#define O2N_UAM_ID "%s"\n' "$UAM_STAMP" > "$UAM_SRC/source/o2n_id.h"
    if [ ! -f "$UAM_SRC/$UAM_BUILD/build.ninja" ]; then
        link_options=()
        if [ -n "$EXE" ] && [[ "$(c++ -dumpmachine)" == *mingw* ]]; then
            # GCC's static link also selects the winpthread archive when needed.
            link_options=(-Dc_link_args=-static -Dcpp_link_args=-static)
        fi
        # meson writes its errors to stdout: shown only when it fails.
        if ! out="$(meson setup --buildtype=release ${link_options[@]+"${link_options[@]}"} \
                    "$UAM_SRC/$UAM_BUILD" "$UAM_SRC" 2>&1)"; then
            echo "$out" >&2
            fail "meson could not set up uam's build"
        fi
    fi
    # The same binary from the same source at any time on this computer: a
    # shader pack build takes a uam of the same binary as the same, without
    # looking at changes.json. GCC's __DATE__ and __TIME__ take this. (Other
    # computers and compilers make other binaries of the same source.)
    SOURCE_DATE_EPOCH="$(git -C "$UAM_SRC" show -s --format=%ct HEAD)" ninja -C "$UAM_SRC/$UAM_BUILD"
    # The binary being replaced, by the hash shader pack builds keep it under
    # (o2n_shbuild.py file_hash) and the source it was built from: compile
    # records written before uam printed its source (--o2n-id) name only the
    # binary, and through this list a later uam still knows which of them its
    # changes leave as they are (tools/shaders/uam/changes.json).
    if [ -f "$UAM_BIN" ] && [ -s "$UAM_BIN.stamp" ]; then
        line="$(python3 -I -c 'import sys; sys.path.insert(0, sys.argv[1])
from o2n_shbuild import file_hash
print(file_hash([sys.argv[2]]))' "$ROOT/tools/shaders" "$UAM_BIN") $(cat "$UAM_BIN.stamp")"
        grep -qxF "$line" "$UAM_BIN.history" 2>/dev/null || echo "$line" >> "$UAM_BIN.history"
    fi
    # Renamed into place: a running compile keeps the old file.
    cp "$UAM_SRC/$UAM_BUILD/uam$EXE" "$UAM_BIN.tmp"
    chmod +x "$UAM_BIN.tmp"
    mv -f "$UAM_BIN.tmp" "$UAM_BIN"
    if [ "$(uname -s)" = Darwin ] && command -v codesign >/dev/null 2>&1; then
        codesign --force --timestamp=none --sign - "$UAM_BIN"
    fi
    echo "$UAM_STAMP" > "$UAM_BIN.stamp"
    echo "shader-tools: built $UAM_BIN"
else
    echo "shader-tools: uam already built at $UAM_BIN"
fi
[ "$UAM_ONLY" = 1 ] && exit 0

# --- translator ----------------------------------------------------------------
XLATE_SC="${O2N_XLATE_SELF_CONTAINED:-0}"
XLATE_STAMP="$(stamp_of tools/shaders/xlate third_party/ryujinx-shader)-sc$XLATE_SC"
publish_options=()
if [ -n "$EXE" ] || [ "$XLATE_SC" = 1 ]; then
    case "$(uname -s):$EXE:$(uname -m)" in
        *:.exe:x86_64) rid=win-x64 ;;
        Linux::x86_64) rid=linux-x64 ;;
        Linux::aarch64) rid=linux-arm64 ;;
        Darwin::arm64) rid=osx-arm64 ;;
        Darwin::x86_64) rid=osx-x64 ;;
        *) fail "no .NET runtime for $(uname -s) $(uname -m)" ;;
    esac
    publish_options=(-r "$rid")
    if [ -n "$EXE" ] || [ "$(uname -s)" = Darwin ]; then
        XLATE_STAMP="$XLATE_STAMP-$rid"
    fi
fi
if [ "$XLATE_SC" = 1 ]; then
    # No ICU on the user's system needed: the translator formats no text by culture.
    publish_options+=(--self-contained true -p:InvariantGlobalization=true)
fi

if stale "$XLATE_OUT/o2n_xlate.dll" "$XLATE_OUT/.o2n-stamp" "$XLATE_STAMP"; then
    need dotnet "the .NET 10 SDK, to build the translator"
    # One kind at a time: a self-contained build leaves the runtime's files.
    rm -rf "${XLATE_OUT:?}"
    # No shared build servers: they outlive the build and hold the tree.
    # Without the commit in the assembly's version: the same translator from
    # the same source at every commit (packs translate again for another).
    dotnet publish "$ROOT/tools/shaders/xlate/o2n_xlate.csproj" -c Release --nologo \
        -o "$XLATE_OUT" --artifacts-path "$ROOT/external/xlate-build" ${publish_options[@]+"${publish_options[@]}"} \
        -nodeReuse:false -p:UseSharedCompilation=false \
        -p:IncludeSourceRevisionInInformationalVersion=false
    if [ "$XLATE_SC" = 1 ]; then
        dn="$(dirname "$(python3 -c 'import os,sys; print(os.path.realpath(sys.argv[1]))' "$(command -v dotnet)")")"
        notice_dirs=("$XLATE_OUT" "$dn")
        if [ "$(uname -s)" = Linux ]; then
            # .NET runs without the LTTng trace provider, which links liblttng-ust.
            rm -f "$XLATE_OUT/libcoreclrtraceptprovider.so"
            notice_dirs+=(/usr/share/licenses/dotnet-runtime)
        fi
        mkdir -p "$XLATE_OUT/licenses"
        for f in LICENSE.txt ThirdPartyNotices.txt; do
            src=""
            for d in "${notice_dirs[@]}"; do
                if [ -f "$d/$f" ]; then src="$d/$f"; break; fi
            done
            [ -n "$src" ] || fail "no $f of the .NET runtime: its licence goes with it"
            cp "$src" "$XLATE_OUT/licenses/dotnet-$f"
        done
        if [ "$(uname -s)" = Darwin ] && command -v codesign >/dev/null 2>&1; then
            ent="$(mktemp "${TMPDIR:-/tmp}/o2n-jit.XXXXXX.plist")"
            cat > "$ent" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>com.apple.security.cs.allow-jit</key>
    <true/>
    <key>com.apple.security.cs.allow-unsigned-executable-memory</key>
    <true/>
</dict>
</plist>
PLIST
            # Strip the .NET runtime's own signatures first: replacing one
            # reads it, and libclrgc.dylib's is refused ("timestamps differ
            # by 182 seconds") on every runner since late 2026-12.
            find "$XLATE_OUT" -type f -name '*.dylib' -exec sh -c 'codesign --remove-signature "$1" 2>/dev/null || true' _ {} \;
            find "$XLATE_OUT" -type f -name '*.dylib' -exec codesign --force --timestamp=none --sign - {} +
            codesign --force --timestamp=none --sign - --entitlements "$ent" "$XLATE_OUT/o2n_xlate"
            rm -f "$ent"
        fi
    fi
    echo "$XLATE_STAMP" > "$XLATE_OUT/.o2n-stamp"
    echo "shader-tools: built $XLATE_OUT/o2n_xlate.dll"
else
    echo "shader-tools: translator already built at $XLATE_OUT/o2n_xlate.dll"
fi

# --- extractor's Python ------------------------------------------------------
venv_python() {
    local py
    local candidates=(bin/python3)
    if [ -n "$EXE" ]; then
        candidates=(Scripts/python.exe bin/python.exe bin/python3.exe bin/python3)
    fi
    for py in "${candidates[@]}"; do
        if [ -x "$VENV/$py" ]; then
            printf '%s\n' "$VENV/$py"
            return
        fi
    done
    return 1
}

REQ="$ROOT/tools/shaders/requirements.txt"
REQ_STAMP="$VENV/.o2n-requirements"
REQ_HASH="$(sha256sum "$REQ" | cut -d' ' -f1)"
if [ "$FORCE" = 1 ] || ! venv_python >/dev/null; then
    rm -f "$REQ_STAMP"
    python3 -m venv "$VENV"
fi
py="$(venv_python)" || fail "no Python executable in $VENV"
if [ ! -f "$REQ_STAMP" ] || [ "$(cat "$REQ_STAMP")" != "$REQ_HASH" ]; then
    rm -f "$REQ_STAMP"
    # lz4, and backports.zstd before Python 3.14, at pinned versions.
    if "$py" -m pip install --quiet -r "$REQ"; then
        printf '%s\n' "$REQ_HASH" > "$REQ_STAMP"
    else
        echo "shader-tools: warning: tools/shaders/requirements.txt was not installed; the extractor falls back to a slow pure-Python LZ4 and skips zstd-compressed files (and lists them)" >&2
    fi
    echo "shader-tools: Python for the extractor in $VENV"
else
    echo "shader-tools: extractor Python already in $VENV"
fi
