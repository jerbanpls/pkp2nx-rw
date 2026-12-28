#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Builds hacBrewPack, which packs a title, into external/bin.
#
# hacBrewPack is GPL-2.0 and stays a program of its own: we neither link it
# nor keep it in the repository. Who gets the program gets its source, which is
# what is named here: build-toolkit.py puts that and this script into a zip.
#
# It is built with another Mbed TLS than the one it brings. That 2.6.1 is
# Apache-2.0 only, which the FSF says does not go together with the GPL-2.0;
# every file of 2.16.12 may also be used under the GPL-2.0 or later.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
top=$PWD

# scripts/toolkit_hacbrewpack.py reads these three.
HBP_URL=https://github.com/gayhearts/hacBrewPack
HBP_COMMIT=1a5f378c1b5747c603f4a50a4a97d86cc7c05fd4
MBED_VERSION=2.16.12
mbed_url=https://github.com/Mbed-TLS/mbedtls/archive/refs/tags/v$MBED_VERSION.tar.gz
# As its release notes give it.
mbed_sha256=294871ab1864a65d0b74325e9219d5bcd6e91c34a3c59270c357bb9ae4d5c393
# Our one change. hacBrewPack writes the title ID into each of the 8
# LocalCommunicationIds. pack-game.py puts the game's own there (a profile's
# local_comm_id), and without it ldn:u refuses the game's local wireless.
# With the patch only the empty ones are filled.
change=$top/scripts/hacbrewpack-local-comm-id.patch

source=$top/external/hacBrewPack-src
mbed=$top/external/mbedtls-src
mbed_archive=$top/external/mbedtls-$MBED_VERSION.tar.gz

system=$(uname -s)
exe=""
make_options=("INCLUDE=-I $mbed/include" "LIBDIR=$mbed/library")
case "$system" in
    MINGW*|MSYS*|CYGWIN*)
        exe=.exe
        # Paths as UTF-8: the player's name can be in them.
        mkdir -p build
        windres tools/lsfg/utf8.rc -o build/hacbrewpack-utf8.o
        make_options+=("LDFLAGS=$top/build/hacbrewpack-utf8.o -static -lmbedtls -lmbedx509 -lmbedcrypto")
        ;;
    Darwin) export MACOSX_DEPLOYMENT_TARGET=13.0 ;;
esac
program=$top/external/bin/hacbrewpack$exe

say() { echo "hacbrewpack: $*"; }
fail() {
    say "$@" >&2
    exit 1
}
have() { command -v "$1" >/dev/null 2>&1; }

if have sha256sum; then
    sha256_of() { sha256sum <"$1" | cut -d' ' -f1; }
elif have shasum; then
    sha256_of() { shasum -a 256 <"$1" | cut -d' ' -f1; }
else
    fail "sha256sum or shasum is required"
fi
[ -f "$change" ] || fail "$change is missing"
change_sha256=$(sha256_of "$change")

# Beside the program stands what it was built from.
made_from() { [ "$(cat "$program.$1" 2>/dev/null)" = "$2" ]; }
if [ -x "$program" ] && made_from commit "$HBP_COMMIT" && made_from mbedtls "$MBED_VERSION" &&
        made_from patch "$change_sha256"; then
    say "already built at $program"
    exit 0
fi

have git || fail "git is required"
have make || fail "make is required"
have cc || fail "a C compiler is required"
have curl || fail "curl is required"
at_once=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)

get_source() {
    if [ ! -d "$source/.git" ]; then
        say "fetching into external/hacBrewPack-src"
        git init --quiet "$source"
        git -C "$source" remote add origin "$HBP_URL"
    fi
    if [ "$(git -C "$source" rev-parse -q --verify HEAD 2>/dev/null)" != "$HBP_COMMIT" ]; then
        git -C "$source" fetch --quiet --depth 1 origin "$HBP_COMMIT"
        git -C "$source" checkout --quiet --force FETCH_HEAD
    fi
    # Undo the patch of an earlier build, which may have been another one.
    git -C "$source" checkout --quiet --force HEAD -- .
    git -C "$source" apply "$change"
    [ -f "$source/src/config.mk" ] || cp "$source/src/config.mk.template" "$source/src/config.mk"
}

get_mbedtls() {
    if [ ! -f "$mbed_archive" ] || [ "$(sha256_of "$mbed_archive")" != "$mbed_sha256" ]; then
        say "fetching Mbed TLS $MBED_VERSION"
        curl -sSfL -o "$mbed_archive.tmp" "$mbed_url"
        if [ "$(sha256_of "$mbed_archive.tmp")" != "$mbed_sha256" ]; then
            rm -f "$mbed_archive.tmp"
            fail "the Mbed TLS archive does not have the pinned SHA-256"
        fi
        mv -f "$mbed_archive.tmp" "$mbed_archive"
    fi
    rm -rf "${mbed:?}"
    mkdir -p "$mbed"
    tar -xzf "$mbed_archive" -C "$mbed" --strip-components=1
}

# Turns on in Mbed TLS's config.h what hacBrewPack needs and is off:
#   CMAC           for the MACs of a keyset's encrypted keyblobs
#   CHECK_PARAMS   hacBrewPack calls mbedtls_cipher_finish with no place for
#                  the length. 2.6.1 answered with an error; 2.16.12 does so
#                  only with this on, and else writes to address 0
#   PARAM_FAILED   and that error is returned, instead of an assert
configure_mbedtls() {
    local config=$mbed/include/mbedtls/config.h option
    sed -e 's|^//\(#define MBEDTLS_CMAC_C\)$|\1|' -e 's|^//\(#define MBEDTLS_CHECK_PARAMS\)$|\1|' \
        -e 's|^//\(#define MBEDTLS_PARAM_FAILED( cond )\) *assert( cond )$|\1 ((void) 0)|' \
        "$config" >"$config.tmp"
    mv -f "$config.tmp" "$config"
    for option in CMAC_C CHECK_PARAMS CIPHER_MODE_XTS CIPHER_MODE_CTR PKCS1_V21; do
        grep -qx "#define MBEDTLS_$option" "$config" ||
            fail "Mbed TLS's config.h does not turn on MBEDTLS_$option"
    done
    grep -qxF '#define MBEDTLS_PARAM_FAILED( cond ) ((void) 0)' "$config" ||
        fail "Mbed TLS's config.h does not set MBEDTLS_PARAM_FAILED"
}

# Each Mbed TLS has a function that the other lacks.
check_linked_mbedtls() { # <program>
    local names
    have nm || return 0
    names=$(nm "$1")
    if ! grep -Eq ' T _?mbedtls_platform_zeroize$' <<<"$names" ||
            grep -Eq ' T _?mbedtls_gf128mul_x_ble$' <<<"$names"; then
        fail "the binary is not linked against Mbed TLS $MBED_VERSION"
    fi
}

mkdir -p external/bin
get_source
get_mbedtls
configure_mbedtls
make -C "$mbed" -j"$at_once" lib >/dev/null
# make does not see that other headers are used now, so nothing old may stay.
rm -f "$source"/src/*.o "$source/src/hacbrewpack$exe"
make -C "$source/src" -j"$at_once" hacbrewpack "${make_options[@]}"
check_linked_mbedtls "$source/src/hacbrewpack$exe"

cp "$source/src/hacbrewpack$exe" "$program.tmp"
chmod +x "$program.tmp"
mv -f "$program.tmp" "$program"
if [ "$system" = Darwin ] && have codesign; then
    codesign --force --timestamp=none --sign - "$program"
fi
echo "$HBP_COMMIT" >"$program.commit"
echo "$MBED_VERSION" >"$program.mbedtls"
echo "$change_sha256" >"$program.patch"
say "built $program (commit ${HBP_COMMIT:0:12}, Mbed TLS $MBED_VERSION)"
