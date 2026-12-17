#!/bin/sh
# Builds and runs the emulated mod hook test (needs clang, ld.lld and qemu-aarch64-static). Exit 0 = all checks passed.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../../.." && pwd)
out=${TMPDIR:-/tmp}/o2n-modhook-test; mkdir -p "$out"; cd "$here"
python3 -I extract.py "$root"
CC="clang --target=aarch64-linux-gnu -march=armv8-a -nostdlib -fno-pic -fno-pie -Wall -Wextra"
$CC -ffreestanding -fno-builtin -O1 -Istub -I"$root/include" -c test.c -o "$out/test.o"
$CC -c game.s -o "$out/game.o"
$CC -c "$root/src/runtime/modhook_asm.s" -o "$out/modhook_asm.o"
$CC -c "$here/native_call.s" -o "$out/native_call.o"
ld.lld -static -e _start --no-rosegment -z norelro "$out/game.o" "$out/test.o" "$out/modhook_asm.o" "$out/native_call.o" -o "$out/test"
qemu-aarch64-static "$out/test"
