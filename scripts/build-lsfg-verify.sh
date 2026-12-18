#!/usr/bin/env bash
# Standalone validator needs neither the shader compiler nor a DLL.
set -euo pipefail
cd "$(dirname "$0")/.."
lib=third_party/lsfg-deko3d
mkdir -p external/bin
flags=()
case "$(uname -s)" in
    MSYS*|MINGW*) flags=(-static) ;;
esac
"${CXX:-c++}" -std=c++20 -O2 ${flags[@]+"${flags[@]}"} -I"$lib/include" tools/lsfg/verify.cpp \
    "$lib"/src/{cache_format,cache_store,dksh,image_graph,sha256,shader_set,pe_resources,spirv_module}.cpp -o external/bin/o2n-lsfg-verify
