// SPDX-License-Identifier: GPL-3.0-or-later
// Switch-only, opt-in via Settings > Mods (mods.ini: skip_build).
// Press Y twice within three seconds after inspecting a building to finish it in place.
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
