# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
#
# o2n-mtp.exe, for Windows only; scripts/build-mtp.sh builds it with MinGW's GCC.
cmake_minimum_required(VERSION 3.20)
project(o2n-mtp CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(o2n-mtp main.cpp wpd.cpp)
target_compile_options(o2n-mtp PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(o2n-mtp PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(o2n-mtp PRIVATE ole32)
target_link_options(o2n-mtp PRIVATE
    -municode                   # it starts at wmain
    -static                     # no DLL of GCC's: the .exe is copied about alone
    -Wl,--no-insert-timestamp)  # the same source gives the same file
