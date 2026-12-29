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
    set(PLATFORM_SWITCH ON CACHE BOOL "the app for the console, not the desktop" FORCE)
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

set(BOREALIS_DIR "${O2N_ROOT}/external/borealis" CACHE PATH "where fetch-borealis.sh put borealis")
set(BOREALIS_LIBRARY "${BOREALIS_DIR}/library")
if(NOT EXISTS "${BOREALIS_LIBRARY}/CMakeLists.txt")
    message(FATAL_ERROR "borealis is missing in ${BOREALIS_DIR}. ./scripts/fetch-borealis.sh gets it")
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
# What the app reads is in its romfs, or in resources/ beside the desktop build.
if(PLATFORM_SWITCH)
    set(O2N_RES "${CMAKE_BINARY_DIR}/romfs")
    # All of it goes into the app, so nothing stays from an older build.
    file(REMOVE_RECURSE "${O2N_RES}" "${CMAKE_BINARY_DIR}/resources.stamp")
else()
    set(BRLS_RESOURCES_DIR "${CMAKE_BINARY_DIR}") # borealis adds the folder's name
    set(O2N_RES "${BRLS_RESOURCES_DIR}/resources")
endif()
include(app.cmake)
o2n_use_borealis()
o2n_read_version()

# --- code shared with the runtime -------------------------------------------------
set(O2N_COMMON config lsfg_status settings_model pgate upscale util wholefile sdroot log patch peek bisect
    dump romfs npdm remove codec)
list(TRANSFORM O2N_COMMON REPLACE "^(.+)$" "${O2N_ROOT}/src/common/\\1.c")
add_library(o2n_common STATIC ${O2N_COMMON})
target_compile_options(o2n_common PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)
target_compile_definitions(o2n_common PRIVATE _GNU_SOURCE _FILE_OFFSET_BITS=64)
target_include_directories(o2n_common PUBLIC "${O2N_ROOT}/include")

# --- files the app reads ----------------------------------------------------------
o2n_copy_texts(en-US/hints.json zh-Hans/hints.json fr/brls.json ru/brls.json)
foreach(folder material img/sys)
    o2n_copy(copy_directory "${BOREALIS_DIR}/resources/${folder}" ${folder})
endforeach()
o2n_copy(copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/res" "")

# ldn_mitm as its author packed it; link_play.cpp installs the program from it
set(LDN_MITM "${O2N_ROOT}/third_party/ldn_mitm/sdcard.zip")
file(SHA256 "${LDN_MITM}" LDN_MITM_SHA)
if(NOT LDN_MITM_SHA STREQUAL c0a2c042f7fe7e6bf736a9dc92aa69d7797615d74b432795d45797b5725dd2f0)
    message(FATAL_ERROR "third_party/ldn_mitm/sdcard.zip is not the file that SOURCE.txt names")
endif()
file(ARCHIVE_EXTRACT INPUT "${LDN_MITM}" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/ldn_mitm" PATTERNS "*/exefs.nsp")
o2n_copy(copy_directory "${CMAKE_CURRENT_BINARY_DIR}/ldn_mitm/atmosphere/contents/4200000000000010" link-play)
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

set(O2N_LICENSE_PARTS settings)
if(PLATFORM_SWITCH)
    list(APPEND O2N_LICENSE_PARTS settings-switch)
elseif(MINGW)
    list(APPEND O2N_LICENSE_PARTS windows-mingw)
endif()
file(GLOB_RECURSE O2N_OWN_RES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/res/*")
o2n_resources(o2n_settings_resources LICENCES ${O2N_LICENSE_PARTS} DEPENDS ${O2N_OWN_RES})
if(PLATFORM_SWITCH)
    gen_dksh("${O2N_RES}/shaders") # borealis's shaders for deko3d
endif()

# --- the app ----------------------------------------------------------------------
set(O2N_SAVE_EDITOR container jksv_zip save_fields stage tables_build tables session session_facts
    session_catalogue)
list(TRANSFORM O2N_SAVE_EDITOR REPLACE "^(.+)$" "${O2N_ROOT}/src/save_editor/\\1.cpp")
add_executable(o2n-settings
    main.cpp kit.cpp drawings.cpp tiles.cpp
    fan.cpp link_play.cpp cloud_islands.cpp cloud_page.cpp games.cpp home.cpp install.cpp install_page.cpp work_view.cpp lsfg_make.cpp lsfg_page.cpp game_tab.cpp langpack.cpp mods_file.cpp console_tab.cpp remove_page.cpp # the pages
    saves_page.cpp saves.cpp saves_restore.cpp save_steps.cpp save_tab.cpp installed_game.cpp
    editor_pages.cpp editor_rows.cpp editor_bag.cpp editor_villagers.cpp editor_moves.cpp editor_upgrades.cpp
    editor_catalog.cpp
    ${O2N_SAVE_EDITOR}
    "${O2N_ROOT}/src/runtime/romfs_list.c" # what the runtime takes of a language pack
    script.cpp)
target_include_directories(o2n-settings PRIVATE "${O2N_ROOT}/src/runtime")
add_dependencies(o2n-settings o2n_settings_resources)
target_compile_definitions(o2n-settings PRIVATE O2N_UI_VERSION="${O2N_VERSION}")
target_compile_options(o2n-settings PRIVATE
    -ffunction-sections -fdata-sections -Wall -Wno-unused-parameter)
target_link_libraries(o2n-settings PRIVATE borealis o2n_common z)
o2n_precompile(o2n-settings)

# --- on the PC: nothing more to do than its name on Windows -------------------------
if(PLATFORM_DESKTOP)
    target_sources(o2n-settings PRIVATE platform_desktop.c platform_desktop_saves.c titles_desktop.c lsfg_engine_desktop.cpp)
    target_compile_definitions(o2n-settings PRIVATE O2N_UI_DESKTOP=1)
    if(WIN32)
        set_property(TARGET o2n-settings PROPERTY OUTPUT_NAME PKP2NX)
        include("${O2N_ROOT}/src/desktop-windows.cmake")
        o2n_desktop_windows(o2n-settings ON)
    endif()
    return()
endif()

# --- on the console: updates, the Rescue app, the .nro files --------------------------
target_sources(o2n-settings PRIVATE exit_switch.c platform_switch.c platform_switch_fan.c platform_switch_saves.c platform_switch_work.c titles_switch.c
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
target_sources(o2n-settings PRIVATE ${O2N_VERIFY})
target_include_directories(o2n-settings PRIVATE "${SWUPD_DIR}" "${MONO}")
target_compile_definitions(o2n-settings PRIVATE PKP_SWITCH_UPDATE=1)
target_link_options(o2n-settings PRIVATE -Wl,--wrap=romfsUnmount,--wrap=__nx_exit)

# Frame generation files from the player's own Lossless.dll, as the PC program makes them
include("${O2N_ROOT}/tools/lsfg/Lsfg.cmake")
add_library(o2n_lsfg_engine STATIC lsfg_engine.cpp)
set_target_properties(o2n_lsfg_engine PROPERTIES CXX_STANDARD 20)
target_compile_options(o2n_lsfg_engine PRIVATE -ffunction-sections -fdata-sections -Wall)
target_link_libraries(o2n_lsfg_engine PRIVATE lsfg)
target_link_libraries(o2n-settings PRIVATE o2n_lsfg_engine)

add_executable(pkp-rescue exit_switch.c rescue_main.cpp rescue.cpp installed_game.cpp repair_flow.cpp repair_view.cpp
    ${O2N_VERIFY})
target_include_directories(pkp-rescue PRIVATE "${SWUPD_DIR}" "${MONO}" "${O2N_ROOT}/include"
    "${O2N_ROOT}/external/borealis/library/include/borealis/extern/nanovg") # stb_truetype.h
target_compile_options(pkp-rescue PRIVATE -ffunction-sections -fdata-sections -Wall)
target_link_options(pkp-rescue PRIVATE -Wl,--gc-sections,-Map=pkp-rescue.map,--wrap=__nx_exit)
target_link_libraries(pkp-rescue PRIVATE o2n_common nx)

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
    COMMAND ${NX_NACPTOOL_EXE} --create "PKP2NX" "Jerbanpls" "${O2N_VERSION}"
            o2n-settings.nacp
    COMMAND ${NX_ELF2NRO_EXE} o2n-settings.elf PKP2NX.nro --icon=${O2N_ICON} --nacp=o2n-settings.nacp
            --romfsdir=${O2N_RES}
    DEPENDS o2n-settings "${O2N_RES_DONE}" "${O2N_ICON}" "${O2N_RESCUE_NRO}"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    COMMENT "Building PKP2NX.nro")
add_custom_target(o2n_settings_nro ALL DEPENDS "${CMAKE_BINARY_DIR}/PKP2NX.nro" "${O2N_RESCUE_NRO}")
