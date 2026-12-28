#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
# For the scripts that build a uam: compiler flags for its parts from Mesa.
#
# Mesa brings its own strndup for Windows. MinGW's newer headers have one too,
# and the two do not compile together. Where the system has it, Mesa's header
# is told that it was already read. The sources stay as they are, so the
# compiler keeps its id and nobody has to build shaders again.
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        if echo '#include <string.h>' | c++ -x c++ -E - 2>/dev/null | grep -qE '[ *]strndup *\('; then
            export CXXFLAGS="${CXXFLAGS:-} -include string.h -DSTRNDUP_H"
        fi
        ;;
esac
