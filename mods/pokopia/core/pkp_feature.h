// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port of upstream game-layer's feature registry entry (core/pkp_feature.h). install runs once at the game's start (o2n_mods_install,
// pkp_mods.cpp; hooks can only be added then). game_frame runs on the game thread once a frame (a hook at layout::kFrameStep), and
// frame right after it on the same thread (the PC's main-thread frame: there is no other thread here). remove is never called
// (the hooks stay; a feature switched off makes its handlers return 0).
#pragma once
#include <cstdint>

#include "core/pkp_hook_set.h"
#include "nxrt/ctx.h"
#include "play_game.h"

namespace nxrt::games::pkp {

struct FeatureInstall {
    uint64_t base;     // main's runtime address
    HookSet& hooks;
};

struct Feature {
    const char* name;
    void (*install)(const FeatureInstall& in) = nullptr;
    void (*remove)() = nullptr;
    void (*frame)(bool in_game, double step_seconds, play::GameFrame* out) = nullptr;
    void (*game_frame)(::Ctx* c) = nullptr;
    bool in_vanilla = false;   // runs in Vanilla Mode too: changes nothing about the game, this console needs it to act as the original
};

}  // namespace nxrt::games::pkp
