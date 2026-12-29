# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
#
# The target lsfg: third_party/lsfg-deko3d with what scripts/fetch-lsfg-prep.sh got. The PC program
# here and the settings app (src/settings) build it in the same way. O2N_ROOT, the repository, is
# set before.
set(UAM_ROOT "${O2N_ROOT}/external/lsfg-uam-src")
set(LSFG_SPIRV_CROSS_ROOT "${O2N_ROOT}/external/lsfg-spirv-cross-src")
set(LSFG_DXBC_ROOT "${O2N_ROOT}/external/lsfg-dxbc-src/thirdparty/dxbc")
set(LSFG_UAM_BRIDGE_ROOT "${CMAKE_CURRENT_LIST_DIR}")
include("${CMAKE_CURRENT_LIST_DIR}/Uam.cmake")
add_subdirectory("${O2N_ROOT}/third_party/lsfg-deko3d" lsfg)
# The files name the commits that made them. A git that refuses to tell gives "unknown", without an error.
foreach(part UAM SPIRV_CROSS)
  get_directory_property(revision DIRECTORY "${O2N_ROOT}/third_party/lsfg-deko3d" DEFINITION LSFG_${part}_COMMIT)
  if(NOT revision MATCHES "^[0-9a-f]+$")
    message(FATAL_ERROR "git does not tell the commit of ${part} in external/")
  endif()
endforeach()
target_include_directories(lsfg_dxbc SYSTEM PUBLIC "${O2N_ROOT}/external/lsfg-vulkan-src/include")
# The translator uses std::array without its header, which only GCC's library forgives.
target_compile_options(lsfg_dxbc PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include array>")
