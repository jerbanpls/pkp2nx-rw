// SPDX-License-Identifier: GPL-3.0-or-later
// Link Play "Interact everywhere". Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's core/pkp_linkplay.cpp
// (itself based on pokopia-native (MIT) coop_interact.c), for game 3.0.0; changes marked "Switch port".
//
// The game keeps a session's permissions in a bit mask in the game manager and rebuilds it in one function (main+0xba740 in 3.0.0,
// 2.0.1a main+0xb0f60) when hosting starts, when a town loads and when the session ends. Online in a story area the player always
// gets the Spectator pattern (bits 23-26 and 31: "certain moves and items can't be used"), whatever the host chose; in Palette Town with
// Spectator Mode off the normal one (bits 1-28 and 30). At the site `movk x13, #1, lsl #32` (adds bit 32, online) x13 holds the
// pattern's bits 0-31 (0x87800000, set a few instructions before) and w22 is the session's Spectator flag (w3 of the call, clear in every
// story area). The hook swaps the pattern for the normal one while the flag is clear. Host and visitor alike; Palette Town, offline
// play and the host's Spectator setting are not touched.
//
// Site, side by side (same registers and shape; 3.0.0 has a 37-bit mask at +0xac, 2.0.1a a 36-bit one at +0x8c):
//   2.0.1a main+0xb1020  mov x13, #0x87800000   3.0.0 main+0xba800  mov x13, #0x87800000
//          +0xb1024..2c  csel w10 / csel w11 / mov w12,#1          +0xba804..0c  same
//          +0xb1030      movk x13, #1, lsl #32 <- hook           +0xba810      movk x13, #1, lsl #32 <- hook
//          +0xb1034      b 0xb1064 (loop)                         +0xba814      b 0xba844 (loop)
// The five words at the site (f2c0002d etc.) are byte-identical in both images and occur once in each.
//
// Switch port: the hook is always installed (hooks can only be added at the game's start) and link_interact_on() is read live. It is a
// mid hook that edits x13 and continues (no "handled" return needed). upstream game-layer's session variant (refusing peers whose setting
// differs) is not ported: the Switch port has no ldn variant API here.
#include "mods/pkp_link_interact.h"

#include <cstdint>

#include "core/pkp_game_version.h"
#include "core/pkp_settings.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp {

// Locked on (owner, 2026-12-17): always true so a stray toggle cannot break Link Play or Cloud Islands building.
bool link_interact_on() { return true; }

namespace {

constexpr const char* kTag = "link_interact";

constexpr uint64_t kSite = M(0xba810);                  // movk x13, #1, lsl #32 (word f2c0002d) in the permission-mask builder (3.0.0)
constexpr uint64_t kSpectatorFlagReg = 22, kPatternReg = 13;
constexpr uint64_t kNormalPattern = 0x5ffffffeull;      // bits 1-28 and 30: Palette Town, Spectator Mode off

uint64_t g_base = 0;
bool g_logged = false;

int h_mask(::Ctx* c, uint64_t, void*) {
    if (!link_interact_on()) return 0;
    if (c->x[kSpectatorFlagReg] & 1) return 0;          // the session's own Spectator flag: left as the game has it
    if (c->x[kPatternReg] == kNormalPattern) return 0;
    c->x[kPatternReg] = kNormalPattern;                 // the movk that follows adds bit 32 (online)
    if (!g_logged) {
        g_logged = true;
        NXLOG_I(kTag, "story-area Link Play session has Palette Town's permissions (Spectator Mode lifted)");
    }
    return 0;
}

void install(const FeatureInstall& in) {
    g_base = in.base;
    in.hooks.add_mid(in.base + kSite, &h_mask);
    NXLOG_I(kTag, "Link Play interact everywhere: %s (hook main+0x%llx)", link_interact_on() ? "on" : "off", static_cast<unsigned long long>(kSite));
}

}  // namespace

extern const Feature kLinkInteractFeature;
const Feature kLinkInteractFeature = {.name = "link_interact", .install = &install};

}  // namespace nxrt::games::pkp
