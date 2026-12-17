cmake_minimum_required(VERSION 3.20)
if(POLICY CMP0207)
    cmake_policy(SET CMP0207 NEW)
endif()

get_filename_component(sdl_bin "${sdl2}" DIRECTORY)
set(sdl_dlls "${sdl2}")
# MSYS2's sdl2-compat loads SDL3 at runtime, outside the PE import table.
file(STRINGS "${sdl2}" sdl3_name REGEX "^SDL3\\.dll$" LIMIT_COUNT 1)
if(sdl3_name)
    list(APPEND sdl_dlls "${sdl_bin}/${sdl3_name}")
endif()

if(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND)
    set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL objdump)
else()
    unset(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND)
endif()
set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM windows+pe)
file(GET_RUNTIME_DEPENDENCIES
    LIBRARIES ${sdl_dlls}
    DIRECTORIES "${sdl_bin}"
    RESOLVED_DEPENDENCIES_VAR dependencies
    PRE_EXCLUDE_REGEXES "^(api|ext)-ms-win-"
    POST_EXCLUDE_REGEXES "[/\\\\][Ss]ystem32[/\\\\]")
file(COPY ${sdl_dlls} ${dependencies} DESTINATION "${destination}")
