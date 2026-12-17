// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_box_tabs.h; changes marked "Switch port".
// Storage box tabs (pkp_box_tabs.cpp): unused cabinet slices back extra pages and tabs offline.
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kBoxTabsFeature;

}  // namespace nxrt::games::pkp
