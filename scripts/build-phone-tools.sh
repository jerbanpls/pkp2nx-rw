#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# Builds what the phone app (android/) brings along to make the shader pack, with
# the same engine as the desktop app (tools/engine):
#
#   <out>/jniLibs/arm64-v8a/lib*.so   the shader compiler and translator, and
#                                     Python. An app may only start programs
#                                     that are named like libraries
#   <out>/assets/kit.tar              the engine's checkout (scripts, tools,
#                                     games) and Python's own files
#   <out>/assets/kit.version          the SHA-256 of that archive
#   <out>/assets/licenses             the texts of all parts of the app
#
# The archive's external/phone-programs says which program goes where: the app
# unpacks the archive and links them (docs/building.md, "The phone app").
#
# usage: scripts/build-phone-tools.sh [<out>]     (default: external/phone/out)
#
# Needs ANDROID_NDK_HOME (r27 or newer), the .NET 10 SDK, and what
# build-shader-tools.sh needs. The engine is taken as git has it at HEAD.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
top=$(pwd -P)

fail() { echo "phone-tools: $*" >&2; exit 1; }
out=${1:-$top/external/phone/out}
[ $# -le 1 ] && [ "${out#-}" = "$out" ] || fail "usage: $0 [<out>]"
: "${ANDROID_NDK_HOME:?the folder of the Android NDK}"
rm -rf "${out:?}/jniLibs" "$out/assets"
mkdir -p "$out/jniLibs/arm64-v8a" "$out/assets"
out=$(cd "$out" && pwd -P)
programs=$out/jniLibs/arm64-v8a

ndk=$(cd "$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64" && pwd -P)
target=aarch64-linux-android30
work=$top/external/phone
mkdir -p "$work/bin"
# Programs that look for a compiler by name get the NDK's, aimed at Android.
for name in clang clang++; do
    printf '#!/bin/sh\nexec "%s/bin/%s" --target=%s "$@"\n' "$ndk" "$name" "$target" >"$work/bin/$name"
    chmod +x "$work/bin/$name"
done
ln -sf "$ndk/bin/llvm-objcopy" "$work/bin/llvm-objcopy"

put() { # <built program> <name>
    "$ndk/bin/llvm-strip" -o "$programs/lib$2.so" "$1"
    chmod +x "$programs/lib$2.so"
    echo "phone-tools: lib$2.so ($(stat -c %s "$programs/lib$2.so") bytes)"
}

# The source comes from the script that builds the same for a PC, at the commit
# and with the patch that stand there.
echo "phone-tools: the PC's compiler first, for its source"
./scripts/build-shader-tools.sh --uam-only

# --- uam ---
# 16 KiB pages are what newer phones have.
options="['-DHAVE___BUILTIN_FFS', '-DHAVE___BUILTIN_FFSLL']" # bionic has both already
cat >"$work/uam.ini" <<INI
[binaries]
c = '$work/bin/clang'
cpp = '$work/bin/clang++'
ar = '$ndk/bin/llvm-ar'
strip = '$ndk/bin/llvm-strip'
[built-in options]
c_args = $options
cpp_args = $options
c_link_args = ['-static', '-Wl,-z,max-page-size=16384']
cpp_link_args = ['-static', '-Wl,-z,max-page-size=16384']
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8-a'
endian = 'little'
INI
[ -f "$work/uam/build.ninja" ] ||
    meson setup --buildtype=release --cross-file "$work/uam.ini" "$work/uam" external/uam-src >/dev/null
SOURCE_DATE_EPOCH=$(git -C external/uam-src show -s --format=%ct HEAD) ninja -C "$work/uam" >/dev/null
put "$work/uam/uam" o2n_uam

# --- the translator: ahead-of-time compiled, one program without .NET ---
rm -rf "$work/xlate"
mkdir -p "$work/xlate/tools/shaders" "$work/xlate/third_party"
cp -r tools/shaders/xlate "$work/xlate/tools/shaders/"
cp -r third_party/ryujinx-shader "$work/xlate/third_party/"
find "$work/xlate" -type d \( -name bin -o -name obj \) -prune -exec rm -rf {} +
PATH=$work/bin:$PATH DOTNET_CLI_TELEMETRY_OPTOUT=1 dotnet publish \
    "$work/xlate/tools/shaders/xlate/o2n_xlate.csproj" -c Release -r linux-bionic-arm64 --nologo -v:q \
    -nodeReuse:false -p:UseSharedCompilation=false -p:PublishAot=true -p:InvariantGlobalization=true \
    -p:StripSymbols=true -p:DisableUnsupportedError=true -p:PublishAotUsingRuntimePack=true \
    -p:IncludeSourceRevisionInInformationalVersion=false -p:PathMap="$work/xlate=." \
    -p:CppCompilerAndLinker=clang -p:ObjCopyName=llvm-objcopy -p:SysRoot="$ndk/sysroot" \
    -p:LinkerFlavor=lld -o "$work/xlate/out" >"$work/xlate.log" 2>&1 ||
    { grep -E 'error' "$work/xlate.log" | sort -u >&2; fail "the translator was not built"; }
put "$work/xlate/out/o2n_xlate" o2n_xlate
# The texts of the .NET that is in it now, as the package that brought it has them.
dotnet_texts=$(find "${NUGET_PACKAGES:-$HOME/.nuget/packages}/microsoft.netcore.app.runtime.nativeaot.linux-bionic-arm64" \
    -mindepth 1 -maxdepth 1 -type d | sort -V | tail -1)
mkdir -p external/xlate/licenses
cp "$dotnet_texts/LICENSE.TXT" external/xlate/licenses/dotnet-LICENSE.txt
cp "$dotnet_texts/THIRD-PARTY-NOTICES.TXT" external/xlate/licenses/dotnet-ThirdPartyNotices.txt

# --- Python ---
./scripts/build-phone-python.sh "$work/python"
put "$work/python/python" python_exec

if grep -alE "$HOME/|$top" "$programs"/*.so; then
    fail "a path of this computer is in the programs above"
fi

# --- the engine ---
kit=$work/kit
rm -rf "$kit"
mkdir -p "$kit/external/xlate"
# The id of the translator's source: the same translator in a newer app leaves what is translated alone.
./scripts/build-shader-tools.sh --translator-id >"$kit/external/xlate/o2n_xlate.source"
# <place in the kit> <program>, one a line
cat >"$kit/external/phone-programs" <<'LIST'
external/bin/o2n-uam libo2n_uam.so
external/xlate/o2n_xlate libo2n_xlate.so
LIST
git archive HEAD LICENSE THIRD_PARTY.md games include/o2n/version.h scripts tools | tar -xf - -C "$kit"
rm -rf "$kit"/tools/{logdrop,lsfg} "$kit"/tools/shaders/{xlate,lsfg}
mv "$work/python/root" "$kit/python"
python3 -I scripts/collect-licenses.py phone --out "$out/assets/licenses" >/dev/null
tar -C "$kit" --format=ustar --owner=0 --group=0 --numeric-owner --sort=name --mtime=@1700000000 \
    -cf "$out/assets/kit.tar" .
sha256sum <"$out/assets/kit.tar" | cut -d' ' -f1 >"$out/assets/kit.version"
echo "phone-tools: kit.tar ($(stat -c %s "$out/assets/kit.tar") bytes)"
