// SPDX-License-Identifier: GPL-3.0-or-later
// Faster walking (pkp_walk_speed.cpp, owner, 2026-12-20, Testing tab): the local player walks and runs faster on the ground.
// Setting: Key::WalkSpeed (mods.ini "walk_speed", percent, 100 = the game's own), read live; needs Key::Testing; single player only.
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kWalkSpeedFeature;

}  // namespace nxrt::games::pkp
