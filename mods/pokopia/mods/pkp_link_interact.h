// SPDX-License-Identifier: GPL-3.0-or-later
// Link Play "Interact everywhere" (pkp_link_interact.cpp): in a story area a Link Play session gets Palette Town's Spectator-Off
// permissions, so visitors can use moves and items, pick up, place and build. Every player of a session should have it on.
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

// Whether the switch is on (read live by the hook).
// [pkp] link_interact_everywhere (settings::Key::LinkInteract), read live.
bool link_interact_on();

extern const Feature kLinkInteractFeature;

}  // namespace nxrt::games::pkp
