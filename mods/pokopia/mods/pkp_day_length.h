// SPDX-License-Identifier: GPL-3.0-or-later
// Longer days (pkp_day_length.cpp, owner, 2026-12-20, Testing tab): the in-game day lasts longer (the game's clock runs slower).
// Setting: Key::DayLength (mods.ini "day_length", percent of a normal day, 100 = the game's own), read each frame; needs Key::Testing;
// single player only, never at the title.
#pragma once
#include <cstdint>

#include "core/pkp_feature.h"

namespace nxrt::games::pkp::day_length {

constexpr int kMaxPercent = 300;

// The clock speed to ask the runtime for (percent of a normal day's length; 100: the game's own): the setting while Testing is on, a
// world is loaded (not the title) and no Link Play session is open; 100 otherwise. Pure, so the host tests check it.
inline uint32_t wanted(bool testing, int setting, bool in_world, bool online) {
    if (!testing || !in_world || online || setting <= 100) return 100;
    return static_cast<uint32_t>(setting > kMaxPercent ? kMaxPercent : setting);
}

extern const Feature kDayLengthFeature;

}  // namespace nxrt::games::pkp::day_length
