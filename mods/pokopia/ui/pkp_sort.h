// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_sort.h; changes marked "Switch port".
// Inventory sort (pkp_sort.cpp): the game's own sort of the bag each time the bag screen opens.
// [pkp] inventory_sort (off, master switch), [pkp] inventory_autosort (off).
// Switch port: the click on "Hold to Sort" is PC-only and dropped; holding X is the game's own.
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kSortFeature;

}  // namespace nxrt::games::pkp
