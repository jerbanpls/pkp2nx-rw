// SPDX-License-Identifier: GPL-3.0-or-later
// Your Own Music (pkp_own_music.cpp).
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {
namespace own_music {
void background();   // the runtime's background thread, about once a second: the files (o2n_mods_background)
}
extern const Feature kOwnMusicFeature;
}  // namespace nxrt::games::pkp
