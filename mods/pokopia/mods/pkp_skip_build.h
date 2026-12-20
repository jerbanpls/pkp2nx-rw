// SPDX-License-Identifier: GPL-3.0-or-later
// Switch-only. Settings > Mods > "Finish all buildings now" (issue #4): finishes every building under construction in place.
// Replaces the Y-Y skip (owner, 2026-12-20).
#pragma once
#include <cstdint>

#include "core/pkp_feature.h"

namespace nxrt::games::pkp::skip_build {

// Game thread (the Settings screen's store hook). True when at least one building was finished. Refuses (false) on a Link Play
// visitor, at the title, on game 2.0.1a, and for buildings with no builder at work.
bool finish_all(::Ctx* c);

extern const Feature kSkipBuildFeature;

}  // namespace nxrt::games::pkp::skip_build
