# The Ounce2NX settings app (homebrew NRO) on borealis, and a desktop build of
# the same screens for scripted screenshots.
#
#   scripts/build-settings.sh switch    -> build/PKP2NX.nro (make does this)
#   scripts/build-settings.sh desktop   -> build/settings-desktop/o2n-settings
#
# borealis (xfangfang's fork) is cloned to external/borealis by
# scripts/bootstrap.sh at a fixed commit.
cmake_minimum_required(VERSION 3.20)

get_filename_component(O2N_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(BOREALIS_DIR "${O2N_ROOT}/external/borealis" CACHE PATH "borealis checkout")
set(BOREALIS_LIBRARY "${BOREALIS_DIR}/library")
if(NOT EXISTS "${BOREALIS_LIBRARY}/CMakeLists.txt")
    message(FATAL_ERROR "No borealis at ${BOREALIS_DIR}: run ./scripts/bootstrap.sh")
endif()

if(NOT PLATFORM_DESKTOP AND NOT PLATFORM_SWITCH)
    set(PLATFORM_SWITCH ON CACHE BOOL "build for switch" FORCE)
endif()
if(PLATFORM_SWITCH)
    set(USE_DEKO3D ON CACHE BOOL "Using deko3d instead of OpenGL." FORCE)
else()
    set(USE_SDL2 ON CACHE BOOL "using sdl2" FORCE)
    # -DO2N_BUNDLED_SDL2=ON builds borealis's own SDL2 (scripts/fetch-borealis.sh
    # --with-sdl2) for a machine without SDL2 development files.
    option(O2N_BUNDLED_SDL2 "build SDL2 from external/borealis instead of the system's" OFF)
    if(O2N_BUNDLED_SDL2)
        set(USE_SYSTEM_SDL2 OFF CACHE BOOL "system SDL2" FORCE)
    else()
        set(USE_SYSTEM_SDL2 ON CACHE BOOL "system SDL2" FORCE)
    endif()
endif()
set(USE_SYSTEM_FMT OFF CACHE BOOL "")
set(USE_SYSTEM_TINYXML2 OFF CACHE BOOL "")
set(USE_SYSTEM_TWEENY OFF CACHE BOOL "")
include(CMakeDependentOption)
include(${BOREALIS_LIBRARY}/cmake/commonOption.cmake)
include(${BOREALIS_LIBRARY}/cmake/toolchain.cmake)

project(o2n_settings C CXX)

if(PLATFORM_SWITCH)
    # borealis's toolchain file sets CMAKE_C_FLAGS / CMAKE_CXX_FLAGS as plain
    # variables (two include paths), which hide devkitPro's cached flags:
    # -march, -D__SWITCH__ and -mtp=soft.
    set(CMAKE_C_FLAGS "$CACHE{CMAKE_C_FLAGS} ${CMAKE_C_FLAGS}")
    set(CMAKE_CXX_FLAGS "$CACHE{CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS}")
    # borealis's deko3d renderer includes glm from devkitPro's portlibs: a
    # glm installed for the host does not reach the Switch compiler.
    if(NOT EXISTS "${DEVKITPRO}/portlibs/switch/include/glm/vec2.hpp")
        message(FATAL_ERROR "glm not found under ${DEVKITPRO}/portlibs/switch: "
            "install the devkitPro package switch-glm")
    endif()
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Read at configure time: a change of version.h configures the build again,
# so an old build folder does not keep the old version.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${O2N_ROOT}/include/o2n/version.h")
file(STRINGS "${O2N_ROOT}/include/o2n/version.h" O2N_VERSION_LINE REGEX "O2N_VERSION")
string(REGEX MATCH "\"([^\"]+)\"" _ "${O2N_VERSION_LINE}")
set(O2N_VERSION "${CMAKE_MATCH_1}")

# --- borealis ---------------------------------------------------------------
if(PLATFORM_DESKTOP)
    set(BRLS_RESOURCES_DIR "${CMAKE_BINARY_DIR}")
endif()
add_subdirectory("${BOREALIS_LIBRARY}" borealis EXCLUDE_FROM_ALL)
# Our notification manager in place of borealis's GPL-3.0 one.
include("${O2N_ROOT}/src/borealis_notify/notification_manager.cmake")

# --- the shared C code (settings, game.ini, dump discovery) ----------------
add_library(o2n_common STATIC
    ${O2N_ROOT}/src/common/config.c
    ${O2N_ROOT}/src/common/lsfg_status.c
    ${O2N_ROOT}/src/common/settings_model.c
    ${O2N_ROOT}/src/common/pgate.c
    ${O2N_ROOT}/src/common/upscale.c
    ${O2N_ROOT}/src/common/util.c
    ${O2N_ROOT}/src/common/sdroot.c
    ${O2N_ROOT}/src/common/log.c
    ${O2N_ROOT}/src/common/patch.c
    ${O2N_ROOT}/src/common/peek.c
    ${O2N_ROOT}/src/common/bisect.c
    ${O2N_ROOT}/src/common/dump.c
    ${O2N_ROOT}/src/common/romfs.c
    ${O2N_ROOT}/src/common/npdm.c
    ${O2N_ROOT}/src/common/remove.c)
target_include_directories(o2n_common PUBLIC ${O2N_ROOT}/include)
target_compile_definitions(o2n_common PRIVATE _GNU_SOURCE _FILE_OFFSET_BITS=64)
target_compile_options(o2n_common PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)

# --- resources: romfs on the console, build/resources on the desktop -------
if(PLATFORM_SWITCH)
    set(O2N_RES "${CMAKE_BINARY_DIR}/romfs")
else()
    set(O2N_RES "${CMAKE_BINARY_DIR}/resources")
endif()
set(O2N_RES_STAMP "${CMAKE_BINARY_DIR}/resources.stamp")
set(O2N_LICENSE_PARTS settings)
if(PLATFORM_DESKTOP AND MINGW)
    list(APPEND O2N_LICENSE_PARTS windows-mingw)
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
file(GLOB O2N_LICENSE_TEXTS CONFIGURE_DEPENDS "${O2N_ROOT}/third_party/licenses/*.txt")
list(APPEND O2N_LICENSE_TEXTS "${O2N_ROOT}/scripts/collect-licenses.py")
set(O2N_RES_COMMANDS
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${BOREALIS_DIR}/resources/i18n" "${O2N_RES}/i18n"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${BOREALIS_DIR}/resources/material" "${O2N_RES}/material"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${BOREALIS_DIR}/resources/img/sys" "${O2N_RES}/img/sys"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/res" "${O2N_RES}"
    # The licences of what the NRO contains, with their index
    # (scripts/collect-licenses.py, docs/licences.md).
    COMMAND "${Python3_EXECUTABLE}" -I "${O2N_ROOT}/scripts/collect-licenses.py" ${O2N_LICENSE_PARTS}
            --out "${O2N_RES}/licenses")
file(GLOB_RECURSE O2N_OWN_RES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/res/*")
if(PLATFORM_DESKTOP)
    # The console draws with its system fonts. borealis's own font folder
    # holds Nintendo's system fonts, which must not be used or shown outside
    # a console, so the desktop build uses IBM Plex (OFL-1.1, external/fonts,
    # fetched by scripts/build-gui.sh) under the file names borealis loads.
    if(NOT EXISTS "${O2N_ROOT}/external/fonts/IBMPlexSans-Regular.ttf")
        message(FATAL_ERROR "No external/fonts: run ./scripts/build-gui.sh once first")
    endif()
    list(APPEND O2N_RES_COMMANDS
        COMMAND ${CMAKE_COMMAND} -E make_directory "${O2N_RES}/font"
        COMMAND ${CMAKE_COMMAND} -E copy "${O2N_ROOT}/external/fonts/IBMPlexSans-Regular.ttf" "${O2N_RES}/font/switch_font.ttf"
        COMMAND ${CMAKE_COMMAND} -E copy "${O2N_ROOT}/external/fonts/IBMPlexSans-Regular.ttf" "${O2N_RES}/font/switch_icons.ttf")
endif()
add_custom_command(OUTPUT "${O2N_RES_STAMP}"
    ${O2N_RES_COMMANDS}
    COMMAND ${CMAKE_COMMAND} -E touch "${O2N_RES_STAMP}"
    DEPENDS ${O2N_OWN_RES} ${O2N_LICENSE_TEXTS}
    COMMENT "Assembling the settings app's resources")
add_custom_target(o2n_settings_resources DEPENDS "${O2N_RES_STAMP}")
if(PLATFORM_SWITCH)
    gen_dksh("${O2N_RES}/shaders")
endif()

# --- the app ----------------------------------------------------------------
set(O2N_UI_SOURCES
    main.cpp
    kit.cpp
    games.cpp
    game_tab.cpp
    console_tab.cpp
    remove_page.cpp
    save_tab.cpp
    "${O2N_ROOT}/src/save_editor/save_reader.cpp"
    "${O2N_ROOT}/src/save_editor/container.cpp"
    "${O2N_ROOT}/src/save_editor/jksv_zip.cpp"
    "${O2N_ROOT}/src/save_editor/save_fields.cpp"
    "${O2N_ROOT}/src/save_editor/stage.cpp"
    "${O2N_ROOT}/src/save_editor/tables_build.cpp"
    "${O2N_ROOT}/src/save_editor/tables.cpp"
    "${O2N_ROOT}/src/save_editor/session.cpp"
    script.cpp)
if(PLATFORM_SWITCH)
    list(APPEND O2N_UI_SOURCES platform_switch.c
        "${BOREALIS_LIBRARY}/lib/platforms/switch/switch_wrapper.c")
else()
    list(APPEND O2N_UI_SOURCES platform_desktop.c)
endif()
add_executable(o2n-settings ${O2N_UI_SOURCES})
add_dependencies(o2n-settings o2n_settings_resources)
target_compile_definitions(o2n-settings PRIVATE O2N_UI_VERSION="${O2N_VERSION}")
target_compile_options(o2n-settings PRIVATE -ffunction-sections -fdata-sections -Wall
    -Wno-unused-parameter)
target_link_libraries(o2n-settings PRIVATE borealis o2n_common z)
if(PLATFORM_DESKTOP)
    target_compile_definitions(o2n-settings PRIVATE O2N_UI_DESKTOP=1)
    if(WIN32)
        set_target_properties(o2n-settings PROPERTIES OUTPUT_NAME PKP2NX)
        include("${O2N_ROOT}/src/desktop-windows.cmake")
        o2n_desktop_windows(o2n-settings ON)
    endif()
else()
    set(O2N_ICON "${CMAKE_CURRENT_SOURCE_DIR}/icon.jpg")
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/PKP2NX.nro"
        COMMAND ${NX_NACPTOOL_EXE} --create "PKP2NX" "PKP2NX, based on Ounce2NX"
                "${O2N_VERSION}" o2n-settings.nacp
        # Its own Rescue app, installed with the folder rename (update.cpp
        # prepareMove).
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_BINARY_DIR}/PKP2NX-Rescue.nro"
                "${O2N_RES}/rescue/PKP2NX-Rescue.nro"
        COMMAND ${NX_ELF2NRO_EXE} o2n-settings.elf PKP2NX.nro --icon=${O2N_ICON}
                --nacp=o2n-settings.nacp --romfsdir=${O2N_RES}
        DEPENDS o2n-settings "${O2N_RES_STAMP}" "${O2N_ICON}" "${CMAKE_BINARY_DIR}/PKP2NX-Rescue.nro"
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
        COMMENT "Building PKP2NX.nro")
    add_custom_target(o2n_settings_nro ALL DEPENDS "${CMAKE_BINARY_DIR}/PKP2NX.nro")
endif()

# Shipping builds never consult a workstation's private signing directory.
set(SWUPD_DIR "${CMAKE_CURRENT_BINARY_DIR}/verification")
set(MONO "${O2N_ROOT}/third_party/monocypher/src")
if(PLATFORM_SWITCH)
    set(PKP_REPOSITORY "$ENV{GITHUB_REPOSITORY}")
    if(NOT PKP_REPOSITORY)
        execute_process(COMMAND git remote get-url origin WORKING_DIRECTORY "${O2N_ROOT}"
                        OUTPUT_VARIABLE PKP_REMOTE OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        string(REGEX REPLACE "^.*github[.]com[:/]" "" PKP_REPOSITORY "${PKP_REMOTE}")
        string(REGEX REPLACE "[.]git$" "" PKP_REPOSITORY "${PKP_REPOSITORY}")
    endif()
    configure_file("${O2N_ROOT}/games/pokopia/swupd_key.h.in" "${SWUPD_DIR}/swupd_key.h"
                   @ONLY NEWLINE_STYLE UNIX)
    file(SHA256 "${SWUPD_DIR}/swupd_key.h" RELEASE_HEADER_HASH)
    if(NOT RELEASE_HEADER_HASH STREQUAL "fa0143e82739ecf467ad23023c598c0a18e8bf41913d4a21e7834fe957627d48")
        message(FATAL_ERROR "Release metadata mismatch. Build from the official checkout or set GITHUB_REPOSITORY to its owner/repository.")
    endif()
    target_compile_definitions(o2n-settings PRIVATE PKP_SWITCH_UPDATE=1)
    target_link_options(o2n-settings PRIVATE -Wl,--wrap=romfsUnmount)
    target_include_directories(o2n-settings PRIVATE "${SWUPD_DIR}" "${MONO}")
    target_sources(o2n-settings PRIVATE rescue.cpp update.cpp update_http.cpp update_ui.cpp
        "${O2N_ROOT}/src/common/codec.c" "${MONO}/monocypher.c"
        "${MONO}/optional/monocypher-ed25519.c")
    add_executable(pkp-rescue rescue_main.cpp rescue.cpp
        "${O2N_ROOT}/src/common/codec.c" "${O2N_ROOT}/src/common/sdroot.c" "${MONO}/monocypher.c"
        "${MONO}/optional/monocypher-ed25519.c")
    target_include_directories(pkp-rescue PRIVATE "${SWUPD_DIR}" "${MONO}" "${O2N_ROOT}/include")
    target_compile_options(pkp-rescue PRIVATE -ffunction-sections -fdata-sections -Wall)
    target_link_options(pkp-rescue PRIVATE -Wl,--gc-sections,-Map=pkp-rescue.map)
    target_link_libraries(pkp-rescue PRIVATE nx)
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/PKP2NX-Rescue.nro"
        COMMAND ${NX_NACPTOOL_EXE} --create "PKP2NX Rescue" "PKP2NX" "${O2N_VERSION}" rescue.nacp
        COMMAND ${NX_ELF2NRO_EXE} pkp-rescue.elf PKP2NX-Rescue.nro --nacp=rescue.nacp --icon=${O2N_ICON}
        DEPENDS pkp-rescue "${O2N_ICON}" VERBATIM)
    add_custom_target(rescue_nro DEPENDS "${CMAKE_BINARY_DIR}/PKP2NX-Rescue.nro")
    add_dependencies(o2n_settings_nro rescue_nro)
endif()
