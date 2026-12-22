# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
#
# Swaps borealis' notification manager for the one in this folder. Use it
# directly after add_subdirectory(borealis): the borealis target loses its
# lib/core/notification_manager.cpp and gains ours, and our include folder
# goes in front, so <borealis/core/notification_manager.hpp> means our header.

# Take borealis' file out of the target, and insist there was exactly one, so
# that a new borealis layout cannot slip past unnoticed.
set(o2n_notify_theirs "/lib/core/notification_manager\\.cpp$")
get_target_property(o2n_notify_sources borealis SOURCES)
set(o2n_notify_found ${o2n_notify_sources})
list(FILTER o2n_notify_found INCLUDE REGEX "${o2n_notify_theirs}")
list(LENGTH o2n_notify_found o2n_notify_count)
if(NOT o2n_notify_count EQUAL 1)
    message(FATAL_ERROR "expected one lib/core/notification_manager.cpp among borealis' "
        "sources, found ${o2n_notify_count}; adjust src/borealis_notify/notification_manager.cmake")
endif()
list(FILTER o2n_notify_sources EXCLUDE REGEX "${o2n_notify_theirs}")
set_target_properties(borealis PROPERTIES SOURCES "${o2n_notify_sources}")

# Ours goes in instead; BEFORE puts the header ahead of borealis' own.
target_include_directories(borealis BEFORE PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
target_sources(borealis PRIVATE "${CMAKE_CURRENT_LIST_DIR}/notification_manager.cpp")
