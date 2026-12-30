// SPDX-License-Identifier: GPL-3.0-or-later
// Achievements (Testing tab, off by default): goals counted from the save in memory. Nothing in the game or the save is changed and nothing
// is sent. What was reached is kept in the game's folder, a file per save (pkp_achievements.cpp).
#pragma once
#include <cstdint>

#include "core/pkp_feature.h"
#include "core/pkp_settings.h"

namespace nxrt::games::pkp {

extern const Feature kAchievementsFeature;

namespace achievements {

struct Goal {
    const char* id;      // its key in the file: never changed or used again for another goal
    const char* title;
    const char* text;    // one sentence
    uint32_t target;
};

inline bool on() { return settings::get_bool(settings::Key::Testing) && settings::get_bool(settings::Key::Achievements); }

int count();
const Goal& goal(int i);
uint32_t progress(int i);        // as last read, at most the target; 0 before a save is read
enum class State : uint8_t { Open, Earned, NotCounted };   // NotCounted: a cheat reached it
State state(int i);
// The save root while the player is in their own world; 0 at the title, in Link Play and on Cloud Island. Game thread.
uint64_t own_save();
// The save's own play time in seconds; false at the title, in Link Play and on Cloud Island.
bool play_time(uint32_t* seconds);

// The save root while the player is in their own world, else 0.
uint64_t own_save();

void background();   // the runtime's background thread, about once a second: the file (o2n_mods_background)

}  // namespace achievements

}  // namespace nxrt::games::pkp
