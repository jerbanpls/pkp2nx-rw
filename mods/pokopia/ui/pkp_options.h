// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_options.h; changes marked "Switch port".
// In-game Options (pkp_options.cpp): the mods' tabs ("Mods", "Items") in the game's own Settings screen.
// Switch port: always installed; the tabs read and write the mods' settings (core/pkp_settings.h, saved to mods.ini by the runtime's
// background thread).
#pragma once

#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kOptionsFeature;

}  // namespace nxrt::games::pkp
