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
// Switch port (time travel): the game's own Save and Quit without its popup, started the next time the pause menu is idle (for
// example when the Settings screen closes), at most kQuitFrames game frames after this call. Any thread.
// The game's Save and Quit at the next idle pause menu. When it cannot run (the game allows no Save and Quit there, as in Link Play, or
// no idle pause menu within 30 s), the clock offset goes back to `restore_offset` (the offset before the change that asked for it).
void save_and_quit(int64_t restore_offset);
}

}  // namespace nxrt::games::pkp
