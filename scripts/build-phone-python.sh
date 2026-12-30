#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# The Python of the phone app: python.org's own build for Android with a small
# program that starts it, and the lz4 module. Left out is what the engine does
# not use there: OpenSSL and SQLite, tests, and the parts for windows and pip.
#
# usage: scripts/build-phone-python.sh <work folder>
#   makes <work folder>/home, the tree for PYTHONHOME, and <work folder>/python
#
# Needs ANDROID_NDK_HOME (r27 or newer) and curl for the two archives.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
top=$(pwd -P)
work=${1:?usage: $0 <work folder>}
: "${ANDROID_NDK_HOME:?the folder of the Android NDK}"

short=3.14
python=python-$short.10-aarch64-linux-android.tar.gz
python_sum=423c80b957330cf0ebb92b9b20f2294c292144a441bdb0ceb8c69d14928e569b
lz4=lz4-4.4.5.tar.gz
lz4_sum=5f0b9e53c1e82e88c10d7c180069363980136b9d7a8306c4dca4f760d60c39f0

bin=$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin
flags=(--target=aarch64-linux-android30 -O2 -Wl,-z,max-page-size=16384)
archives=$top/external/phone/dl

fetch() { # <address> <file> <SHA-256>
    if [ ! -f "$archives/$2" ]; then
        curl -fsSL --retry 3 -o "$archives/$2.part" "$1"
        mv "$archives/$2.part" "$archives/$2"
    fi
    echo "$3  $archives/$2" | sha256sum --check --quiet
}

mkdir -p "$archives"
fetch "https://www.python.org/ftp/python/$short.10/$python" "$python" "$python_sum"
fetch "https://files.pythonhosted.org/packages/source/l/lz4/$lz4" "$lz4" "$lz4_sum"

rm -rf "${work:?}/home" "$work/unpacked" "$work/python"
mkdir -p "$work/home/lib" "$work/unpacked"
tar -xzf "$archives/$python" -C "$work/unpacked" ./prefix
tar -xzf "$archives/$lz4" -C "$work/unpacked"
prefix=$work/unpacked/prefix
source=$work/unpacked/${lz4%.tar.gz}
link=(-I"$prefix/include/python$short" -L"$prefix/lib" "-lpython$short")

cp "$prefix/lib/libpython$short.so" "$work/home/lib/"
tar -C "$prefix/lib" --exclude=test --exclude=tests --exclude=idlelib --exclude=tkinter \
    --exclude=turtledemo --exclude=ensurepip --exclude=venv --exclude=pydoc_data --exclude=__pycache__ \
    --exclude=sqlite3 --exclude='config-*' --exclude='_sqlite3.*' --exclude='_ssl.*' \
    --exclude='_hashlib.*' --exclude='_test*' --exclude='_ctypes_test*' --exclude='xx*' \
    --exclude='_xx*' -cf - "python$short" | tar -xf - -C "$work/home/lib"

"$bin/clang" "${flags[@]}" -fPIE -pie android/python/launcher.c "${link[@]}" -o "$work/python"

packages=$work/home/lib/python$short/site-packages
mkdir -p "$packages/lz4/block"
cp "$source"/lz4/{__init__,version}.py "$source/LICENSE" "$packages/lz4/"
cp "$source/lz4/block/__init__.py" "$packages/lz4/block/"
for module in _version block/_block; do
    built=$packages/lz4/$module.cpython-${short/./}-aarch64-linux-android.so
    "$bin/clang" "${flags[@]}" -fPIC -shared -I"$source/lz4libs" "$source/lz4/$module.c" \
        "$source"/lz4libs/lz4{,hc}.c "${link[@]}" -o "$built"
    "$bin/llvm-strip" "$built"
done
rm -rf "$work/unpacked"
