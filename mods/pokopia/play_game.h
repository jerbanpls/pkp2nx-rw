// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port of the play-mode types the ported mods name (upstream game-layer src/gfx/play/play_types.h, play_game.h). There is no PC host
// on the Switch: no keybindings, mouse or window; only the names stay so the ported code compiles.
#pragma once
#include <cstdint>

namespace nxrt::play {

enum class Act : uint8_t {
    None = 0,
    MoveForward, MoveBack, MoveLeft, MoveRight,
    LookUp, LookDown, LookLeft, LookRight,
    DpadUp, DpadDown, DpadLeft, DpadRight,
    BtnA, BtnB, BtnX, BtnY, BtnL, BtnR, BtnZL, BtnZR, BtnPlus, BtnMinus, BtnLStick, BtnRStick,
    MouseMode, Save,
    kCount
};

struct GameFrame {};   // the PC host's per-frame output: nothing on the Switch

}  // namespace nxrt::play
