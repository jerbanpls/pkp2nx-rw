// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port: past the title with no press, once, after our own reload (pkp_title_continue.cpp, 2026-12-16; owner: time travel should be
// seamless). Ported from upstream game-layer's world/shared/pkp_world_title.cpp (the world server's title skip), armed here by
// save_now::save_and_quit() and, with "Skip the title" on, at the game's start.
#pragma once

#include "core/pkp_feature.h"

namespace nxrt::games::pkp::title_continue {

// The next title screen continues the save by itself (any thread). It disarms after that one title, or after about 3 minutes.
void arm();
// The save before our reload failed: no title comes, a later one waits for a press (any thread).
void disarm();

extern const Feature kTitleContinueFeature;

}  // namespace nxrt::games::pkp::title_continue
