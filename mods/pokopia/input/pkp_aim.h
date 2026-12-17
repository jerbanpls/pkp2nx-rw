// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's input/pkp_aim.h; changes marked "Switch port".
// Camera aim (pkp_aim.cpp): ability and tool targets are aimed where the camera looks, not where the character faces. [pkp] camera_aim
// (Key::CameraAim) and camera_aim_reach (Key::CameraAimReach) are read live.
// Switch port: the native-touch pointer ray (set_pointer, clear_pointer, pointer_target) is left out: there is no touch pointer here.
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kAimFeature;

namespace aim {

// Any thread: the local player's object, 0 when none is loaded (the title, a loading screen).
uint64_t player();
// Any thread: the local player is loaded (player() != 0; indoors too, where no follow camera runs).
bool player_live();

}  // namespace aim

}  // namespace nxrt::games::pkp
