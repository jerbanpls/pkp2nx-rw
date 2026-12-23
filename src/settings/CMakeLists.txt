# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
#
# The settings app. scripts/build-settings.sh builds it in one of two ways:
#   switch     PKP2NX.nro, and the Rescue app PKP2NX-Rescue.nro inside it
#   desktop    the same screens in a window on the PC, for scripted screenshots
# Both draw with borealis (xfangfang's), which scripts/bootstrap.sh fetches to external/borealis.
cmake_minimum_required(VERSION 3.20)
get_filename_component(O2N_ROOT ../.. ABSOLUTE)

# --- borealis, first half: what it wants to know before project() -------------
if(NOT PLATFORM_DESKTOP)
    set(PLATFORM_SWITCH ON CACHE BOOL "build for switch" FORCE)
endif()
option(O2N_BUNDLED_SDL2 "desktop: build SDL2 from borealis's copy (fetch-borealis.sh --with-sdl2)" OFF)
if(PLATFORM_SWITCH)
    set(USE_DEKO3D ON CACHE BOOL "draw with deko3d" FORCE)
else()
    set(O2N_SYSTEM_SDL2 ON)
    if(O2N_BUNDLED_SDL2)
        set(O2N_SYSTEM_SDL2 OFF)
    endif()
    set(USE_SDL2 ON CACHE BOOL "using sdl2" FORCE)
    set(USE_SYSTEM_SDL2 ${O2N_SYSTEM_SDL2} CACHE BOOL "system SDL2" FORCE)
endif()
foreach(lib FMT TINYXML2 TWEENY)
    set(USE_SYSTEM_${lib} OFF CACHE BOOL "")
endforeach()

set(BOREALIS_DIR "${O2N_ROOT}/external/borealis" CACHE PATH "borealis checkout")
set(BOREALIS_LIBRARY "${BOREALIS_DIR}/library")
if(NOT EXISTS "${BOREALIS_LIBRARY}/CMakeLists.txt")
    message(FATAL_ERROR "No borealis at ${BOREALIS_DIR}: run ./scripts/bootstrap.sh")
endif()
include(CMakeDependentOption) # commonOption.cmake uses it
foreach(part commonOption toolchain)
    include("${BOREALIS_LIBRARY}/cmake/${part}.cmake")
endforeach()

project(o2n_settings C CXX)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

if(PLATFORM_SWITCH)
    # toolchain.cmake sets the flags as ordinary variables, and those hide the cached ones with
    # devkitPro's processor and __SWITCH__ flags. Both are needed.
    foreach(language C CXX)
        string(PREPEND CMAKE_${language}_FLAGS "$CACHE{CMAKE_${language}_FLAGS} ")
    endforeach()
    # Asked for by name: with a glm for the PC installed, the compiler would only complain later.
    set(O2N_PORTLIBS "${DEVKITPRO}/portlibs/switch")
    if(NOT EXISTS "${O2N_PORTLIBS}/include/glm/vec2.hpp")
        message(FATAL_ERROR "glm not found under ${O2N_PORTLIBS}: install the devkitPro package switch-glm")
    endif()
endif()

# --- borealis, second half ------------------------------------------------------
if(PLATFORM_DESKTOP)
    set(BRLS_RESOURCES_DIR "${CMAKE_BINARY_DIR}")
endif()
add_subdirectory("${BOREALIS_LIBRARY}" borealis EXCLUDE_FROM_ALL)
# Its notification manager is replaced by ours.
include("${O2N_ROOT}/src/borealis_notify/notification_manager.cmake")

# --- the version ----------------------------------------------------------------
# From version.h while configuring; a build folder configures again when that file changes.
set(O2N_VERSION_H "${O2N_ROOT}/include/o2n/version.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${O2N_VERSION_H}")
file(STRINGS "${O2N_VERSION_H}" O2N_VERSION REGEX "O2N_VERSION")
string(REGEX REPLACE "^[^\"]*\"([^\"]+)\".*$" "\\1" O2N_VERSION "${O2N_VERSION}")

# --- code shared with the runtime -------------------------------------------------
set(O2N_COMMON config lsfg_status settings_model pgate upscale util sdroot log patch peek bisect
    dump romfs npdm remove)
list(TRANSFORM O2N_COMMON REPLACE "^(.+)$" "${O2N_ROOT}/src/common/\\1.c")
add_library(o2n_common STATIC ${O2N_COMMON})
target_compile_options(o2n_common PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)
target_compile_definitions(o2n_common PRIVATE _GNU_SOURCE _FILE_OFFSET_BITS=64)
target_include_directories(o2n_common PUBLIC "${O2N_ROOT}/include")

# --- files the app reads: its romfs, or resources/ beside the desktop build ---------
if(PLATFORM_SWITCH)
    set(O2N_RES "${CMAKE_BINARY_DIR}/romfs")
else()
    set(O2N_RES "${CMAKE_BINARY_DIR}/resources")
endif()
set(O2N_COPY)
macro(o2n_copy how from to)
    list(APPEND O2N_COPY COMMAND ${CMAKE_COMMAND} -E ${how} "${from}" "${O2N_RES}/${to}")
endmacro()
foreach(folder i18n material img/sys)
    o2n_copy(copy_directory "${BOREALIS_DIR}/resources/${folder}" ${folder})
endforeach()
o2n_copy(copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/res" "")
if(PLATFORM_DESKTOP)
    # A console has its own fonts. borealis carries copies of those, but they may only be used on
    # a console: the desktop build gets IBM Plex (OFL-1.1) under the names borealis looks for.
    set(O2N_PLEX "${O2N_ROOT}/external/fonts/IBMPlexSans-Regular.ttf")
    if(NOT EXISTS "${O2N_PLEX}")
        message(FATAL_ERROR "No external/fonts: run ./scripts/build-gui.sh once first")
    endif()
    list(APPEND O2N_COPY COMMAND ${CMAKE_COMMAND} -E make_directory "${O2N_RES}/font")
    o2n_copy(copy "${O2N_PLEX}" font/switch_font.ttf)
    o2n_copy(copy "${O2N_PLEX}" font/switch_icons.ttf)
endif()

# The licences of all that is in the app (docs/licences.md).
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(O2N_COLLECT "${O2N_ROOT}/scripts/collect-licenses.py")
set(O2N_LICENSE_PARTS settings)
if(PLATFORM_DESKTOP AND MINGW)
    list(APPEND O2N_LICENSE_PARTS windows-mingw)
endif()

file(GLOB O2N_LICENSE_TEXTS CONFIGURE_DEPENDS "${O2N_ROOT}/third_party/licenses/*.txt")
file(GLOB_RECURSE O2N_OWN_RES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/res/*")
set(O2N_RES_STAMP "${CMAKE_BINARY_DIR}/resources.stamp")
add_custom_command(OUTPUT "${O2N_RES_STAMP}"
    ${O2N_COPY}
    COMMAND "${Python3_EXECUTABLE}" -I "${O2N_COLLECT}" ${O2N_LICENSE_PARTS} --out "${O2N_RES}/licenses"
    COMMAND ${CMAKE_COMMAND} -E touch "${O2N_RES_STAMP}"
    DEPENDS "${O2N_COLLECT}" "${O2N_ROOT}/scripts/licences.ini" ${O2N_LICENSE_TEXTS} ${O2N_OWN_RES}
    COMMENT "Assembling the settings app's resources")
add_custom_target(o2n_settings_resources DEPENDS "${O2N_RES_STAMP}")
if(PLATFORM_SWITCH)
    gen_dksh("${O2N_RES}/shaders") # borealis's shaders for deko3d
endif()

# --- the app ----------------------------------------------------------------------
set(O2N_SAVE_EDITOR save_reader container jksv_zip save_fields stage tables_build tables session)
list(TRANSFORM O2N_SAVE_EDITOR REPLACE "^(.+)$" "${O2N_ROOT}/src/save_editor/\\1.cpp")
add_executable(o2n-settings
    main.cpp kit.cpp
    games.cpp game_tab.cpp console_tab.cpp remove_page.cpp save_tab.cpp # the pages
    ${O2N_SAVE_EDITOR}
    script.cpp)
add_dependencies(o2n-settings o2n_settings_resources)
target_compile_definitions(o2n-settings PRIVATE O2N_UI_VERSION="${O2N_VERSION}")
target_compile_options(o2n-settings PRIVATE
    -ffunction-sections -fdata-sections -Wall -Wno-unused-parameter)
target_link_libraries(o2n-settings PRIVATE borealis o2n_common z)

# --- on the PC: nothing more to do than its name on Windows -------------------------
if(PLATFORM_DESKTOP)
    target_sources(o2n-settings PRIVATE platform_desktop.c)
    target_compile_definitions(o2n-settings PRIVATE O2N_UI_DESKTOP=1)
    if(WIN32)
        set_property(TARGET o2n-settings PROPERTY OUTPUT_NAME PKP2NX)
        include("${O2N_ROOT}/src/desktop-windows.cmake")
        o2n_desktop_windows(o2n-settings ON)
    endif()
    return()
endif()

# --- on the console: updates, the Rescue app, the .nro files --------------------------
target_sources(o2n-settings PRIVATE platform_switch.c
    "${BOREALIS_LIBRARY}/lib/platforms/switch/switch_wrapper.c"
    rescue.cpp update.cpp update_http.cpp update_ui.cpp version_check.cpp)

# The app installs only what is signed with the key in this header, for this repository. The
# header is made from games/pokopia/swupd_key.h.in alone, never from a key on this computer, and
# has to come out as the one the releases use.
set(PKP_REPOSITORY "$ENV{GITHUB_REPOSITORY}")
if(NOT PKP_REPOSITORY)
    execute_process(COMMAND git -C "${O2N_ROOT}" remote get-url origin
        OUTPUT_VARIABLE PKP_REPOSITORY OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    string(REGEX REPLACE "^.*github[.]com[:/]|[.]git$" "" PKP_REPOSITORY "${PKP_REPOSITORY}")
endif()
set(SWUPD_DIR "${CMAKE_CURRENT_BINARY_DIR}/verification")
configure_file("${O2N_ROOT}/games/pokopia/swupd_key.h.in" "${SWUPD_DIR}/swupd_key.h"
    @ONLY NEWLINE_STYLE UNIX)
file(SHA256 "${SWUPD_DIR}/swupd_key.h" O2N_KEY_HEADER)
if(NOT O2N_KEY_HEADER STREQUAL "fa0143e82739ecf467ad23023c598c0a18e8bf41913d4a21e7834fe957627d48")
    message(FATAL_ERROR "Release metadata mismatch. Build from the official checkout or set GITHUB_REPOSITORY to its owner/repository.")
endif()

set(MONO "${O2N_ROOT}/third_party/monocypher/src")
set(O2N_VERIFY "${MONO}/monocypher.c" "${MONO}/optional/monocypher-ed25519.c")
target_sources(o2n-settings PRIVATE "${O2N_ROOT}/src/common/codec.c" ${O2N_VERIFY})
target_include_directories(o2n-settings PRIVATE "${SWUPD_DIR}" "${MONO}")
target_compile_definitions(o2n-settings PRIVATE PKP_SWITCH_UPDATE=1)
target_link_options(o2n-settings PRIVATE -Wl,--wrap=romfsUnmount)

add_executable(pkp-rescue rescue_main.cpp rescue.cpp
    "${O2N_ROOT}/src/common/codec.c" "${O2N_ROOT}/src/common/sdroot.c" ${O2N_VERIFY})
target_include_directories(pkp-rescue PRIVATE "${SWUPD_DIR}" "${MONO}" "${O2N_ROOT}/include")
target_compile_options(pkp-rescue PRIVATE -ffunction-sections -fdata-sections -Wall)
target_link_options(pkp-rescue PRIVATE -Wl,--gc-sections,-Map=pkp-rescue.map)
target_link_libraries(pkp-rescue PRIVATE nx)

set(O2N_ICON "${CMAKE_CURRENT_SOURCE_DIR}/icon.jpg")
set(O2N_RESCUE_NRO "${CMAKE_BINARY_DIR}/PKP2NX-Rescue.nro")
add_custom_command(OUTPUT "${O2N_RESCUE_NRO}"
    COMMAND ${NX_NACPTOOL_EXE} --create "PKP2NX Rescue" "PKP2NX" "${O2N_VERSION}" rescue.nacp
    COMMAND ${NX_ELF2NRO_EXE} pkp-rescue.elf PKP2NX-Rescue.nro --nacp=rescue.nacp --icon=${O2N_ICON}
    DEPENDS pkp-rescue "${O2N_ICON}"
    VERBATIM)
# The app brings the Rescue app in its romfs and installs it when it renames its folder
# (update.cpp, prepareMove).
add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/PKP2NX.nro"
    COMMAND ${CMAKE_COMMAND} -E copy "${O2N_RESCUE_NRO}" "${O2N_RES}/rescue/PKP2NX-Rescue.nro"
    COMMAND ${NX_NACPTOOL_EXE} --create "PKP2NX" "PKP2NX, based on Ounce2NX" "${O2N_VERSION}"
            o2n-settings.nacp
    COMMAND ${NX_ELF2NRO_EXE} o2n-settings.elf PKP2NX.nro --icon=${O2N_ICON} --nacp=o2n-settings.nacp
            --romfsdir=${O2N_RES}
    DEPENDS o2n-settings "${O2N_RES_STAMP}" "${O2N_ICON}" "${O2N_RESCUE_NRO}"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    COMMENT "Building PKP2NX.nro")
add_custom_target(o2n_settings_nro ALL DEPENDS "${CMAKE_BINARY_DIR}/PKP2NX.nro" "${O2N_RESCUE_NRO}")
