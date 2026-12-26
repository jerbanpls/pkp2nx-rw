# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
#
# The desktop app, for Linux, Windows and macOS. scripts/build-gui.sh builds it to
# build/gui/pkp2nx-gui, with the folders it needs beside it: resources/ and engine/.
#
# Its look (kit) and the script driver come from the settings app, src/settings. What is not in
# the repository is fetched before: borealis, portable-file-dialogs, and the IBM Plex fonts, as
# the console's own that borealis uses do not go into this app.
cmake_minimum_required(VERSION 3.20)
project(o2n_gui C CXX)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

get_filename_component(O2N_ROOT ../.. ABSOLUTE)
set(O2N_SETTINGS_SRC "${O2N_ROOT}/src/settings")

# A folder that a script fetches; `file` tells if it is there.
function(o2n_fetched var folder file script what)
    set(${var} "${O2N_ROOT}/external/${folder}" CACHE PATH "${what}")
    if(NOT EXISTS "${${var}}/${file}")
        message(FATAL_ERROR "No ${what} at ${${var}}: run ./scripts/${script}")
    endif()
endfunction()
o2n_fetched(BOREALIS_DIR borealis library/CMakeLists.txt fetch-borealis.sh "borealis")
o2n_fetched(PFD_DIR portable-file-dialogs portable-file-dialogs.h fetch-pfd.sh "portable-file-dialogs")
o2n_fetched(O2N_FONTS fonts IBMPlexSans-Regular.ttf fetch-fonts.sh "fonts")

# --- borealis ----------------------------------------------------------------
# Linux has an SDL2 of its own; elsewhere borealis builds the copy it brings.
string(COMPARE EQUAL "${CMAKE_HOST_SYSTEM_NAME}" "Linux" O2N_HOST_IS_LINUX)
option(O2N_GUI_SYSTEM_SDL2 "use the system's SDL2" ${O2N_HOST_IS_LINUX})
option(O2N_UI_TOURS "play the button presses in the file O2N_UI_SCRIPT, for our screenshots" ON)
option(WIN32_TERMINAL "Show a console window on Windows" OFF)

foreach(switch PLATFORM_DESKTOP USE_SDL2)
    set(${switch} ON CACHE BOOL "the desktop app: always on" FORCE)
endforeach()
set(USE_SYSTEM_SDL2 ${O2N_GUI_SYSTEM_SDL2} CACHE BOOL "borealis: do not build its own SDL2" FORCE)
foreach(lib FMT TINYXML2 TWEENY)
    set(USE_SYSTEM_${lib} OFF CACHE BOOL "")
endforeach()
set(BRLS_RESOURCES_DIR ".") # ./resources/: the app changes to its own folder

set(CMAKE_CXX_STANDARD 17) # for borealis too
include(CMakeDependentOption) # commonOption.cmake uses it
include("${BOREALIS_DIR}/library/cmake/commonOption.cmake")
include("${BOREALIS_DIR}/library/cmake/toolchain.cmake")
include("${O2N_SETTINGS_SRC}/app.cmake")
o2n_use_borealis()

# --- files beside the app -------------------------------------------------------
o2n_read_version()
set(O2N_RES "${CMAKE_BINARY_DIR}/resources")
o2n_copy_texts(en-US/hints.json)
foreach(folder material img/sys)
    o2n_copy(copy_directory "${BOREALIS_DIR}/resources/${folder}" "${folder}")
endforeach()
# font.ttf is the name of borealis' regular face. The other two are loaded by desk.cpp.
list(APPEND O2N_COPY COMMAND ${CMAKE_COMMAND} -E make_directory "${O2N_RES}/font")
o2n_copy(copy "${O2N_FONTS}/IBMPlexSans-Regular.ttf" font/font.ttf)
o2n_copy(copy "${O2N_FONTS}/IBMPlexSans-SemiBold.ttf" font/semibold.ttf)
o2n_copy(copy "${O2N_FONTS}/IBMPlexMono-Regular.ttf" font/mono.ttf)
o2n_copy(copy_directory "${O2N_SETTINGS_SRC}/res" "")
# The pictures Setup offers as the loading screen.
set(O2N_LOADING "${O2N_ROOT}/assets/loading")
foreach(picture light dark)
    o2n_copy(copy "${O2N_LOADING}/${picture}.png" img/loading_${picture}.png)
endforeach()

# The AppImage adds the licences of the libraries it brings.
set(O2N_LICENSE_PARTS gui)
if(MINGW)
    list(APPEND O2N_LICENSE_PARTS windows-mingw)
endif()
if((WIN32 OR APPLE) AND NOT O2N_GUI_SYSTEM_SDL2)
    list(APPEND O2N_LICENSE_PARTS bundled-sdl2)
endif()
o2n_resources(o2n_gui_resources LICENCES ${O2N_LICENSE_PARTS}
    DEPENDS "${O2N_LOADING}/light.png" "${O2N_LOADING}/dark.png"
            "${O2N_SETTINGS_SRC}/res/img/o2n_icon.png" "${O2N_FONTS}/IBMPlexSans-Regular.ttf")

# What downloads for the app is always its own: a checkout's could be anyone's.
set(O2N_FETCH engine/o2n_fetch.py)
add_custom_command(OUTPUT ${O2N_FETCH}
    COMMAND ${CMAKE_COMMAND} -E copy "${O2N_ROOT}/tools/${O2N_FETCH}" ${O2N_FETCH}
    DEPENDS "${O2N_ROOT}/tools/${O2N_FETCH}")
add_custom_target(o2n_gui_fetch DEPENDS ${O2N_FETCH})

# --- the app --------------------------------------------------------------------
add_executable(pkp2nx-gui
    main.cpp app.cpp
    # the pages
    home_tab.cpp games_tab.cpp setup_tab.cpp console_tab.cpp saves_tab.cpp help_tab.cpp log_tab.cpp
    settings_tab.cpp
    # what they are made of
    desk.cpp cards.cpp widgets.cpp pick.cpp icon.cpp
    # the engine and what the app does itself
    engine.cpp proc.cpp tasks.cpp game_state.cpp prepare.cpp
    connection.cpp saves.cpp json.cpp paths.cpp appupdate.cpp selfupdate.cpp onlyone.cpp
    "${O2N_SETTINGS_SRC}/kit.cpp" "${O2N_SETTINGS_SRC}/drawings.cpp")
if(O2N_UI_TOURS)
    target_sources(pkp2nx-gui PRIVATE "${O2N_SETTINGS_SRC}/script.cpp")
    target_compile_definitions(pkp2nx-gui PRIVATE O2N_UI_TOURS=1)
endif()
add_dependencies(pkp2nx-gui o2n_gui_resources o2n_gui_fetch)
target_compile_definitions(pkp2nx-gui PRIVATE O2N_UI_DESKTOP=1 O2N_UI_VERSION="${O2N_VERSION}")
target_include_directories(pkp2nx-gui PRIVATE
    "${O2N_SETTINGS_SRC}" "${PFD_DIR}" "${O2N_ROOT}/third_party/stb")
if(MSVC)
    set(O2N_WARNINGS /W3 /utf-8)
else()
    set(O2N_WARNINGS -Wall -Wno-unused-parameter)
endif()
target_compile_options(pkp2nx-gui PRIVATE ${O2N_WARNINGS})
target_link_libraries(pkp2nx-gui PRIVATE borealis)
o2n_precompile(pkp2nx-gui)
if(WIN32)
    enable_language(RC)
    target_sources(pkp2nx-gui PRIVATE pkp2nx.rc)
    target_link_libraries(pkp2nx-gui PRIVATE ole32 shell32 uuid)
    if(NOT WIN32_TERMINAL)
        set_property(TARGET pkp2nx-gui PROPERTY WIN32_EXECUTABLE TRUE)
    endif()
    include("${O2N_ROOT}/src/desktop-windows.cmake")
    o2n_desktop_windows(pkp2nx-gui "${O2N_GUI_SYSTEM_SDL2}")
endif()
if(UNIX AND NOT APPLE)
    find_package(Threads REQUIRED)
    target_link_libraries(pkp2nx-gui PRIVATE Threads::Threads)
endif()
