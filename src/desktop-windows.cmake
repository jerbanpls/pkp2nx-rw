function(o2n_desktop_windows target system_sdl2)
    if(MINGW)
        # Keep GCC, libstdc++ and winpthread in the executable. CMake links
        # the system SDL2 import library explicitly when that build is selected.
        target_link_options(${target} PRIVATE -static)
    endif()
    if(system_sdl2)
        find_package(SDL2 CONFIG REQUIRED)
        get_target_property(sdl2_type SDL2::SDL2 TYPE)
        if(sdl2_type STREQUAL "SHARED_LIBRARY")
            add_custom_target(${target}-sdl2
                COMMAND ${CMAKE_COMMAND}
                    "-Dsdl2=$<TARGET_FILE:SDL2::SDL2>"
                    "-Ddestination=$<TARGET_FILE_DIR:${target}>"
                    "-DCMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND=${CMAKE_OBJDUMP}"
                    -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/copy-sdl2-dlls.cmake"
                VERBATIM)
            add_dependencies(${target} ${target}-sdl2)
        endif()
    endif()
endfunction()
