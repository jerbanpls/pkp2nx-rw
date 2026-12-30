#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Builds what a PC needs for the shaders, into external/:
#
#   external/bin/o2n-uam     the compiler: devkitPro's uam (MIT) with our
#                            tools/shaders/uam/o2n-uam.patch
#   external/xlate/          the translator, tools/shaders/xlate with Ryujinx's
#                            shader library from third_party/
#   external/shader-venv/    a Python with lz4, for the extractor
#
# usage: scripts/build-shader-tools.sh [--force] [--uam-only | --translator-id]
#   --uam-only   just the compiler, which the runtime's own build uses too
#   --force      also what is up to date. Otherwise only what has other sources
#                than last time is built; a stamp beside each part tells
#   --translator-id   builds nothing, prints the id of the source of a translator
#                that brings its own .NET (the phone's is built elsewhere)
#
# The compiler needs git, a C++ compiler, meson, ninja, bison, flex and Python 3
# with mako; the translator the .NET 10 SDK.
#
# With O2N_XLATE_SELF_CONTAINED=1 the translator brings its own .NET and the
# licence texts of that (external/xlate/licenses/). The toolkit and the desktop
# app have this one, so that nobody needs to install .NET.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
top=$PWD

# tests/test_uam_changes.py reads this one.
UAM_COMMIT=5a5afc2bae8b55409ab36ba45be63fcb73f68993
uam_source=$top/external/uam-src
uam_patch=tools/shaders/uam/o2n-uam.patch
xlate=$top/external/xlate
venv=$top/external/shader-venv

system=$(uname -s)
exe="" uam_build=build
case "$system" in
    MINGW*|MSYS*|CYGWIN*) exe=.exe uam_build=build-windows ;;
    Darwin) export MACOSX_DEPLOYMENT_TARGET=13.0 ;;
esac
uam=$top/external/bin/o2n-uam$exe

all=no uam_only=no only_id=no
for option in "$@"; do
    case "$option" in
        --force) all=yes ;;
        --uam-only) uam_only=yes ;;
        --translator-id) only_id=yes ;;
        *)
            echo "usage: $0 [--force] [--uam-only | --translator-id]" >&2
            exit 2
            ;;
    esac
done

say() { echo "shader-tools: $*"; }
fail() {
    say "$@" >&2
    exit 1
}
have() { command -v "$1" >/dev/null 2>&1; }
need() { # <program> <what for>
    have "$1" || fail "$1 is required ($2)"
}

if have sha256sum; then
    hash=(sha256sum)
elif have shasum; then
    hash=(shasum -a 256)
else
    fail "sha256sum or shasum is required"
fi

# "hash  path" of each file in these folders, in the same order everywhere.
hashes_of() { # <path...> [<find's tests...>]
    find "$@" -type f ! -path '*/bin/*' ! -path '*/obj/*' ! -name '*.pyc' -print0 |
        LC_ALL=C sort -z | xargs -0 "${hash[@]}" | sed 's/ \*/  /'
}
digits() { "${hash[@]}" | cut -c1-16; }

# 16 digits that stand for the content of files or folders. Written into
# compiled shaders' records (uam's), so it must come out alike everywhere and
# always: the commit, then the files, hashed.
stamp_of() { # <path...>
    {
        echo "$UAM_COMMIT"
        hashes_of "$@"
    } | digits
}
up_to_date() { # <what was built> <its stamp file> <stamp>
    [ "$all" = no ] && [ -e "$1" ] && [ "$(cat "$2" 2>/dev/null)" = "$3" ]
}
sign() { # <codesign options...>, for macOS
    codesign --force --timestamp=none --sign - "$@"
}
can_sign() { [ "$system" = Darwin ] && have codesign; }

# --- the compiler ---

get_uam_source() { # <stamp>
    if [ ! -d "$uam_source/.git" ]; then
        say "cloning uam into external/uam-src"
        git clone --quiet https://github.com/devkitPro/uam "$uam_source"
    fi
    git -C "$uam_source" fetch --quiet origin
    git -C "$uam_source" checkout --quiet --force "$UAM_COMMIT"
    git -C "$uam_source" clean --quiet -fdx -e build -e build-windows
    git -C "$uam_source" apply "$top/$uam_patch"
    # What `o2n-uam --o2n-id` prints. In a file of its own, which is not part
    # of the patch and which git clean takes away again.
    echo "#define O2N_UAM_ID \"$1\"" >"$uam_source/source/o2n_id.h"
}

configure_uam() {
    local said options=()
    [ ! -f "$uam_source/$uam_build/build.ninja" ] || return 0
    if [ -n "$exe" ] && [[ "$(c++ -dumpmachine)" == *mingw* ]]; then
        # Only so does GCC take its thread library into the program as well.
        # And paths as UTF-8: the player's name can be in them.
        mkdir -p build
        windres tools/lsfg/utf8.rc -o build/uam-utf8.o
        # A list, as meson does not split at a comma. The path is a Windows one
        # already, and MSYS2 leaves the option alone.
        export MSYS2_ARG_CONV_EXCL=-Dcpp_link_args=
        options=(-Dc_link_args=-static
            "-Dcpp_link_args=['-static','$(cygpath -m "$top/build/uam-utf8.o")']")
    fi
    # Quiet unless it fails; meson has its errors on stdout.
    said=$(meson setup --buildtype=release ${options[@]+"${options[@]}"} \
        "$uam_source/$uam_build" "$uam_source" 2>&1) || {
        echo "$said" >&2
        fail "meson could not prepare external/uam-src/$uam_build"
    }
}

# Shader packs remember which uam compiled a shader. From before --o2n-id they
# know only the program's hash. This list tells which source such a program had,
# so that changes.json can say whether its shaders are still good.
remember_old_uam() {
    local line
    [ -f "$uam" ] && [ -s "$uam.stamp" ] || return 0
    line=$(python3 -I -c 'import sys
sys.path.insert(0, "tools/shaders")
import o2n_shbuild
print(o2n_shbuild.file_hash(sys.argv[1:]), end=" ")' "$uam"; cat "$uam.stamp")
    grep -qxF "$line" "$uam.history" 2>/dev/null || echo "$line" >>"$uam.history"
}

build_uam() {
    local stamp program
    stamp=$(stamp_of "$uam_patch")
    if up_to_date "$uam" "$uam.stamp" "$stamp"; then
        say "uam already built at $uam"
        return
    fi
    need git "to get uam's source"
    for program in meson ninja c++ bison flex; do
        need "$program" "to build uam"
    done
    python3 -c 'import mako' 2>/dev/null || fail "Python's mako is required (to build uam)"
    get_uam_source "$stamp"
    configure_uam
    # Compilers write the time into a program. With the commit's time in its
    # place the same source gives the same program here, today and tomorrow, and
    # a shader pack build sees at once that nothing is new.
    SOURCE_DATE_EPOCH=$(git -C "$uam_source" show -s --format=%ct HEAD) \
        ./scripts/ninja.sh -C "$uam_source/$uam_build"
    # A build folder that was copied here with a checkout goes on compiling the
    # sources of the place it came from.
    [ "$("$uam_source/$uam_build/uam$exe" --o2n-id)" = "$stamp" ] ||
        fail "external/uam-src/$uam_build builds other sources than external/uam-src; delete that folder and try again"
    remember_old_uam
    # By a rename, for a compile that is still running with the old one.
    cp "$uam_source/$uam_build/uam$exe" "$uam.tmp"
    chmod +x "$uam.tmp"
    mv -f "$uam.tmp" "$uam"
    if can_sign; then sign "$uam"; fi
    echo "$stamp" >"$uam.stamp"
    say "built $uam"
}

# --- the translator ---

dotnet_system() { # .NET's name for this computer
    case "$system$exe-$(uname -m)" in
        *.exe-x86_64) echo win-x64 ;;
        Linux-x86_64) echo linux-x64 ;;
        Linux-aarch64) echo linux-arm64 ;;
        Darwin-x86_64) echo osx-x64 ;;
        Darwin-arm64) echo osx-arm64 ;;
        *) fail "no .NET runtime for $system $(uname -m)" ;;
    esac
}

add_dotnet_licences() {
    local home text folder places
    home=$(dirname "$(python3 -c 'import os, sys; print(os.path.realpath(sys.argv[1]))' \
        "$(command -v dotnet)")")
    places=("$xlate" "$home")
    [ "$system" != Linux ] || places+=(/usr/share/licenses/dotnet-runtime)
    mkdir -p "$xlate/licenses"
    for text in LICENSE.txt ThirdPartyNotices.txt; do
        for folder in "${places[@]}" ""; do
            [ -n "$folder" ] || fail "no $text of the .NET runtime: its licence goes with it"
            [ ! -f "$folder/$text" ] || break
        done
        cp "$folder/$text" "$xlate/licenses/dotnet-$text"
    done
}

# .NET makes code while it runs, which macOS allows only to a program signed
# with these two rights.
sign_translator() {
    local rights
    rights=$(mktemp "${TMPDIR:-/tmp}/o2n-jit.XXXXXX.plist")
    {
        echo '<?xml version="1.0" encoding="UTF-8"?>'
        echo '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">'
        echo '<plist version="1.0"><dict>'
        printf '<key>com.apple.security.cs.%s</key><true/>\n' allow-jit allow-unsigned-executable-memory
        echo '</dict></plist>'
    } >"$rights"
    # Microsoft's signatures go first. codesign reads the old one when it
    # replaces it, and since late 2026-12 refuses that of libclrgc.dylib
    # ("timestamps differ by 182 seconds").
    find "$xlate" -type f -name '*.dylib' \
        -exec sh -c 'codesign --remove-signature "$1" 2>/dev/null || true' _ {} \;
    find "$xlate" -type f -name '*.dylib' -exec codesign --force --timestamp=none --sign - {} +
    sign --entitlements "$rights" "$xlate/o2n_xlate"
    rm -f "$rights"
}

# The translator finds its GLSL helpers by their full names. With a wrong name it
# starts, but gives up on each shader that needs one.
check_helper_names() {
    local library=third_party/ryujinx-shader/src/Ryujinx.Graphics.Shader file name
    for file in "$top/$library"/CodeGen/Glsl/HelperFunctions/*.glsl; do
        name=Ryujinx.Graphics.Shader.CodeGen.Glsl.HelperFunctions.${file##*/}
        LC_ALL=C grep -aqF "$name" "$xlate/Ryujinx.Graphics.Shader.dll" ||
            fail "the translator was built without its helper $name"
    done
}

# What decides the text that the translator writes: its source, without the
# self-tests and the papers, .NET's major version, and options that .NET's own
# number formatting follows. A shader pack is translated again when this changes
# (tool_hashes in tools/shaders/o2n_shb_tools.py), and not for a new .NET 10.x.
source_id() { # <.NET's version> <option...>
    local version=$1
    shift
    {
        echo "dotnet ${version%%.*}" "$@"
        hashes_of tools/shaders/xlate third_party/ryujinx-shader ! -name '*Test.cs' \
            ! -name '*.md' ! -name 'LICENSE*' ! -name .gitignore
    } | digits
}

# It formats nothing for people, and so needs no ICU library.
no_icu=-p:InvariantGlobalization=true

build_translator() {
    local own_dotnet=${O2N_XLATE_SELF_CONTAINED:-0} stamp target options=() text_options=()
    stamp=$(stamp_of tools/shaders/xlate third_party/ryujinx-shader)-sc$own_dotnet
    if [ -n "$exe" ] || [ "$own_dotnet" = 1 ]; then
        target=$(dotnet_system)
        options=(-r "$target")
        [ -z "$exe" ] && [ "$system" != Darwin ] || stamp+=-$target
    fi
    if up_to_date "$xlate/o2n_xlate.dll" "$xlate/.o2n-stamp" "$stamp"; then
        say "translator already built at $xlate/o2n_xlate.dll"
        return
    fi
    need dotnet "the .NET 10 SDK, to build the translator"
    if [ "$own_dotnet" = 1 ]; then
        text_options=("$no_icu")
        options+=(--self-contained true "${text_options[@]}")
    fi
    # Compile servers would go on running and keep files here open.
    options+=(-nodeReuse:false -p:UseSharedCompilation=false)
    # The commit in the version would make each commit's translator another one,
    # and shader packs would be translated anew for nothing.
    options+=(-p:IncludeSourceRevisionInInformationalVersion=false)
    # Empty first: a .NET left from the other kind of build must not stay.
    rm -rf "${xlate:?}"
    dotnet publish "$top/tools/shaders/xlate/o2n_xlate.csproj" -c Release --nologo \
        -o "$xlate" --artifacts-path "$top/external/xlate-build" "${options[@]}"
    check_helper_names
    if [ "$own_dotnet" = 1 ]; then
        # Only for tracing, and it asks for a library that not everybody has.
        [ "$system" != Linux ] || rm -f "$xlate/libcoreclrtraceptprovider.so"
        add_dotnet_licences
        if can_sign; then sign_translator; fi
    fi
    source_id "$(dotnet --version)" ${text_options[@]+"${text_options[@]}"} >"$xlate/o2n_xlate.source"
    echo "$stamp" >"$xlate/.o2n-stamp"
    say "built $xlate/o2n_xlate.dll"
}

# --- the extractor's Python ---

venv_python() {
    local file files=(bin/python3)
    [ -z "$exe" ] || files=(Scripts/python.exe bin/python.exe bin/python3.exe bin/python3)
    for file in "${files[@]}"; do
        if [ -x "$venv/$file" ]; then
            echo "$venv/$file"
            return
        fi
    done
    return 1
}

set_up_python() {
    local list=$top/tools/shaders/requirements.txt note=$venv/.o2n-requirements wanted python
    wanted=$("${hash[@]}" <"$list" | cut -d' ' -f1)
    if [ "$all" = yes ] || ! venv_python >/dev/null; then
        rm -f "$note"
        python3 -m venv "$venv"
    fi
    python=$(venv_python) || fail "no Python executable in $venv"
    if [ "$(cat "$note" 2>/dev/null)" = "$wanted" ]; then
        say "extractor Python already in $venv"
        return
    fi
    rm -f "$note"
    if "$python" -m pip install --quiet -r "$list"; then
        echo "$wanted" >"$note"
    else
        say "warning: tools/shaders/requirements.txt was not installed; the extractor falls back to a slow pure-Python LZ4 and skips zstd-compressed files (and lists them)" >&2
    fi
    say "Python for the extractor in $venv"
}

if [ "$only_id" = yes ]; then
    need dotnet "the .NET 10 SDK, whose version is part of the id"
    source_id "$(dotnet --version)" "$no_icu"
    exit
fi
mkdir -p external/bin
build_uam
if [ "$uam_only" = no ]; then
    build_translator
    set_up_python
fi
