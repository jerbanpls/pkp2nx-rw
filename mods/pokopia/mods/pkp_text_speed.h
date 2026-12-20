// SPDX-License-Identifier: GPL-3.0-or-later
// Switch-only. Settings > Testing > "Text speed" (owner, 2026-12-20, PKP1.3-pre2): the letter-by-letter reveal of message text runs
// faster. Only the reveal: a message still waits for its button press, and the game's own pauses inside a message stay.
#pragma once
#include <cstdint>

#include "core/pkp_feature.h"

namespace nxrt::games::pkp::text_speed {

// The factor for a row position (0 the game's own speed, 1 Fast, 2 Faster, 3 Instant); 1 for anything else.
float factor(int pos);

extern const Feature kTextSpeedFeature;

}  // namespace nxrt::games::pkp::text_speed
