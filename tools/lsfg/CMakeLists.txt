# o2n-lsfg-prep: host tool that runs the vendored lsfg-deko3d prepare step on
# the user's own Lossless.dll and writes the shader cache. GPL-3.0-or-later.
# Configure through scripts/build-lsfg-prep.sh.
cmake_minimum_required(VERSION 3.22)
project(o2n_lsfg_prep LANGUAGES C CXX)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
get_filename_component(O2N_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
include(Lsfg.cmake)
add_executable(o2n-lsfg-prep main.cpp)
if(WIN32)
  enable_language(RC)
  target_sources(o2n-lsfg-prep PRIVATE utf8.rc)
  target_link_options(o2n-lsfg-prep PRIVATE -static -s)
endif()
set_target_properties(o2n-lsfg-prep PROPERTIES CXX_STANDARD 20 CXX_EXTENSIONS OFF)
target_link_libraries(o2n-lsfg-prep PRIVATE lsfg)
