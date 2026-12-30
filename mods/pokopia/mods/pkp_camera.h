// SPDX-License-Identifier: GPL-3.0-or-later
// Camera Distance and Building Camera (pkp_camera.cpp, Testing tab): the outdoor camera farther away, always or while building.
// Settings: Key::CameraDistance (mods.ini "camera_distance", percent, 100 = the game's own) and Key::BuildingCamera, read live; both
// need Key::Testing; single player only.
#pragma once
#include "core/pkp_feature.h"

namespace nxrt::games::pkp {

extern const Feature kCameraFeature;

}  // namespace nxrt::games::pkp
