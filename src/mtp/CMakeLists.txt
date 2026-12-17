# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.20)
project(o2n-mtp LANGUAGES CXX)

add_executable(o2n-mtp main.cpp)
set_target_properties(o2n-mtp PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO)
target_compile_definitions(o2n-mtp PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(o2n-mtp PRIVATE -Wall -Wextra -Wpedantic)
target_link_options(o2n-mtp PRIVATE -municode -static-libgcc -static-libstdc++
    -Wl,--no-insert-timestamp)
# GCC adds libstdc++ after this list. Include winpthreads before its references
# are seen so the driver's implicit -lpthread cannot satisfy them from a DLL.
target_link_libraries(o2n-mtp PRIVATE ole32
    -Wl,--whole-archive -Wl,-Bstatic winpthread -Wl,-Bdynamic -Wl,--no-whole-archive)
