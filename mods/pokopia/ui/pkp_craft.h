// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_craft.h; changes marked "Switch port".
// Crafting search (pkp_craft.cpp): a "(Y) Search" key guide in the crafting screen; Y asks for a word on the game's keyboard and the
// recipe list keeps the recipes whose item name holds it. [pkp] craft_search (off by default).
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kCraftFeature;   // a key guide client (pkp_key_guide.h): the Search entry (Switch port: no click, Y is read from the game's pad state)

}  // namespace nxrt::games::pkp
