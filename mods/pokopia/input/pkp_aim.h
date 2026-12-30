// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's input/pkp_aim.h; changes marked "Switch port".
// Camera aim (pkp_aim.cpp): ability and tool targets are aimed where the camera looks, not where the character faces. [pkp] camera_aim
// (Key::CameraAim) and camera_aim_reach (Key::CameraAimReach) are read live.
// Switch port: the native-touch pointer ray (set_pointer, clear_pointer, pointer_target) is left out: there is no touch pointer here.
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kAimFeature;

// The point the follow camera looks at (the player) and the way it looks, whatever Key::CameraAim says. False while another camera is
// active or the player uses the game's mouse mode.
bool camera_look(uint64_t player, float from[3], float dir[3]);

}  // namespace nxrt::games::pkp
