// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// A USB mouse aims where its cursor is. The runtime hands the game a pointer on 1920x1080 (src/runtime/usb_mouse.c), as the game asked
// for. The game draws its cursor on a canvas of that size, but the ray from the cursor into the world counts in pixels of the game's own
// screen. On a Switch 2 in its dock both are 1920x1080; here the screen is smaller, and the ray went too far right and down. The place is
// turned into the screen's pixels where the ray is asked for, and nowhere else, so the cursor stays where it was.
#include <cstdint>

#include "core/pkp_feature.h"
#include "core/pkp_game_version.h"
#include "core/pkp_guest.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp {
namespace {

constexpr uint64_t kRayAsked = M(0x349fec);   // the only bl to the ray; s0, s1 = the cursor's place
constexpr uint64_t kGraphics = M(0x3732800);  // -> + kDisplay -> + kScreen -> + kScreenSize: s32 width, height
constexpr uint64_t kDisplay = 0xf0, kScreen = 0x18, kScreenSize = 0x4340;
constexpr float kPointerWidth = 1920.f, kPointerHeight = 1080.f;

uint64_t g_base = 0;
uint64_t g_logged = 0;

struct Size { int32_t width, height; };

int h_ray(::Ctx* c, uint64_t, void*) {
    const uint64_t screen = guest::deref(guest::deref(guest::deref(g_base + kGraphics) + kDisplay) + kScreen);
    Size size{};
    if (!guest::read(screen + kScreenSize, size) || size.width <= 0 || size.height <= 0) return 0;
    const float x = c->v[0].f[0], y = c->v[1].f[0];
    c->v[0].f[0] = x * static_cast<float>(size.width) / kPointerWidth;
    c->v[1].f[0] = y * static_cast<float>(size.height) / kPointerHeight;
    // Asked every frame while the mouse aims: a line only when the screen's size is another one.
    const uint64_t now = static_cast<uint64_t>(size.width) << 32 | static_cast<uint32_t>(size.height);
    if (g_logged != now) {
        g_logged = now;
        NXLOG_I("usb_mouse", "the cursor at %d, %d of 1920x1080 aims at %d, %d of the game's %dx%d", static_cast<int>(x),
                static_cast<int>(y), static_cast<int>(c->v[0].f[0]), static_cast<int>(c->v[1].f[0]), size.width, size.height);
    }
    return 0;
}

void install(const FeatureInstall& in) {
    g_base = in.base;
    in.hooks.add_call(in.base + kRayAsked, &h_ray);
}

}  // namespace

extern const Feature kUsbMouseFeature;
const Feature kUsbMouseFeature = {.name = "usb_mouse", .install = &install, .in_vanilla = true};

}  // namespace nxrt::games::pkp
