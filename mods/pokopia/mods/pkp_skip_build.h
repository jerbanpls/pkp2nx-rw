// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port only (no upstream game-layer counterpart): "Skip building time" (pkp_skip_build.cpp, 2026-12-16). When the game builds a building's
// "will be done at HH:MM" text, the finish time is remembered; the Time tab's "Skip building time" row sets the date rows to a minute after
// it, and leaving the screen time-travels and reloads (the Time tab's own commit).
#pragma once
#include <cstdint>

#include "core/pkp_feature.h"

namespace nxrt::games::pkp::skip_build {

struct Last {
    int64_t finish = 0;     // game time (posix seconds, console + clock offset) when the building last checked is done; 0: none yet
    bool done = false;      // it was already done when checked
    bool online = false;    // it was checked during a Link Play session
    uint32_t type = 0;      // the building's type id (for the log)
};

// The building checked last (any thread).
Last last();

extern const Feature kSkipBuildFeature;

}  // namespace nxrt::games::pkp::skip_build
