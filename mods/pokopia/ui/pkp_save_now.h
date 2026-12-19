// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_save_now.h; changes marked "Switch port".
// Game layer: the pause menu's Save prompt (pkp_save_now.cpp). [pkp] save_now, on by default.
#pragma once
#include <cstdint>
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kSaveNowFeature;

// Switch port: for the Settings tab. Asks the game's autosave to save now (the same save as the prompt); done on the next game
// frame, with a notice in the log. Any thread.
namespace save_now {
void request();
// Switch port (time travel): the clock offset becomes `target` when the game's own Save and Quit (without its popup) starts at an
// idle pause menu: right away when the Settings screen closes into the pause menu, else the next time the pause menu opens (V1,
// 2026-12-18: the owner closed the pause menu at once and the old 30 s wait dropped the travel). Until then the game keeps its clock.
// A new call replaces a waiting travel. Where the game allows no Save and Quit (Link Play) the travel is dropped. Any thread.
void travel(int64_t target);
void cancel_travel();
// True while a travel waits for the pause menu; its target offset in *target.
bool travel_waiting(int64_t* target);
}

}  // namespace nxrt::games::pkp
