// SPDX-License-Identifier: GPL-3.0-or-later
// Link Play "Interact everywhere" (pkp_link_interact.cpp): in a story area a Link Play session gets Palette Town's Spectator-Off
// permissions, so visitors can use moves and items, pick up, place and build. Always on: with it off for one
// player, building in Link Play and on Cloud Islands breaks.
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kLinkInteractFeature;

}  // namespace nxrt::games::pkp
