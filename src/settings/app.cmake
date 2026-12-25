# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
#
# What the settings app and the desktop app (src/gui) build in the same way. Both set before:
#   O2N_ROOT       the repository
#   BOREALIS_DIR   the checkout of borealis
#   O2N_RES        the folder for the files the app reads

# Headers that nearly every C++ file here reads and that hardly ever change, read once for all of
# an app: borealis, and with it most of the C++ library. None of ours: a change in one would
# compile everything again. borealis itself is compiled as it always was: it won nothing.
function(o2n_precompile target)
    target_precompile_headers(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:<borealis.hpp$<ANGLE-R>>"
        "$<$<COMPILE_LANGUAGE:CXX>:<algorithm$<ANGLE-R>>"
        "$<$<COMPILE_LANGUAGE:CXX>:<filesystem$<ANGLE-R>>"
        "$<$<COMPILE_LANGUAGE:CXX>:<fstream$<ANGLE-R>>")
endfunction()

# ccache, where there is one: what was compiled before is not compiled again, after a clean or in
# another checkout too. A choice of your own (CMAKE_CXX_COMPILER_LAUNCHER) stays. It takes
# precompiled headers only when told that __TIME__ and the like do not matter in them.
find_program(O2N_CCACHE ccache)
if(O2N_CCACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
    foreach(language C CXX)
        set(CMAKE_${language}_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env
            CCACHE_SLOPPINESS=pch_defines,time_macros "${O2N_CCACHE}")
    endforeach()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fpch-preprocess>)
    endif()
endif()

# One program linked at a time: that takes memory, not cores.
set_property(GLOBAL PROPERTY JOB_POOLS o2n_link=1)
set(CMAKE_JOB_POOL_LINK o2n_link)

# borealis, with our notification manager in the place of its own.
macro(o2n_use_borealis)
    add_subdirectory("${BOREALIS_DIR}/library" borealis EXCLUDE_FROM_ALL)
    include("${O2N_ROOT}/src/borealis_notify/notification_manager.cmake")
endmacro()

# O2N_VERSION from version.h. It is read while configuring, so a build folder has to configure
# again when that file changes, or it would keep the old version.
macro(o2n_read_version)
    set(O2N_VERSION_H "${O2N_ROOT}/include/o2n/version.h")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${O2N_VERSION_H}")
    file(STRINGS "${O2N_VERSION_H}" O2N_VERSION REGEX "O2N_VERSION")
    string(REGEX REPLACE "^[^\"]*\"([^\"]+)\".*$" "\\1" O2N_VERSION "${O2N_VERSION}")
endmacro()

# Notes a file (how: copy) or a folder (copy_directory) for O2N_RES.
set(O2N_COPY)
macro(o2n_copy how from to)
    list(APPEND O2N_COPY COMMAND ${CMAKE_COMMAND} -E ${how} "${from}" "${O2N_RES}/${to}")
endmacro()

# Notes borealis' button texts, each named LANGUAGE/FILE. Not its whole i18n folder: demo.json and
# scroll.json are its demo app's, and borealis reads every file there is at each start.
macro(o2n_copy_texts)
    foreach(text ${ARGN})
        get_filename_component(language "${text}" DIRECTORY)
        list(APPEND O2N_COPY COMMAND ${CMAKE_COMMAND} -E make_directory "${O2N_RES}/i18n/${language}")
        o2n_copy(copy "${BOREALIS_DIR}/resources/i18n/${text}" "i18n/${text}")
    endforeach()
endmacro()

# The target that fills O2N_RES with what was noted, and with the licences of all that is in the
# app (docs/licences.md). It does so again when one of the files after DEPENDS changes.
#   o2n_resources(<target> LICENCES <builds of collect-licenses.py...> DEPENDS <files...>)
# O2N_RES_DONE is the file that is new each time.
set(O2N_RES_DONE "${CMAKE_BINARY_DIR}/resources.stamp")
function(o2n_resources target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "LICENCES;DEPENDS")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(collect "${O2N_ROOT}/scripts/collect-licenses.py")
    file(GLOB texts CONFIGURE_DEPENDS "${O2N_ROOT}/third_party/licenses/*.txt")
    add_custom_command(OUTPUT "${O2N_RES_DONE}"
        ${O2N_COPY}
        COMMAND "${Python3_EXECUTABLE}" -I "${collect}" ${arg_LICENCES} --out "${O2N_RES}/licenses"
        COMMAND ${CMAKE_COMMAND} -E touch "${O2N_RES_DONE}"
        DEPENDS "${collect}" "${O2N_ROOT}/scripts/licences.ini" ${texts} ${arg_DEPENDS}
        COMMENT "Filling ${O2N_RES}")
    add_custom_target(${target} DEPENDS "${O2N_RES_DONE}")
endfunction()
