// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs Minimap on a made-up map widget. frame() does what the game's 0x1076430 does each frame: 0x107645c writes whether the pause menu
// is open, the hook runs, and 0x10766c8 moves the map from state to state.
#include <sys/mman.h>

#include <cassert>
#include <cmath>
#include <cstring>

#include "core/pkp_feature.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;
namespace nxrt::games::pkp { extern const Feature kMinimapFeature; }

namespace {
uint8_t* g_mem;
constexpr uint64_t kSize = 0x6000000;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t state() { return base() + 0x5000000; }
uint64_t map() { return base() + 0x4000000; }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }

bool g_on, g_testing = true, g_online, g_menu, g_hud = true, g_room;
int g_player, g_calls, g_moves, g_pictures;
float g_y, g_opened_at;   // the map's place, and where it was when it last opened
uint32_t g_height = 1080;
nxrt::InlineHookFn g_hook;

uint32_t& map_state() { return at<uint32_t>(map() + 0xa4); }
uint8_t& wanted() { return at<uint8_t>(map() + 0xc4); }

void frame() {
    wanted() = g_menu && !g_player;   // 0x107645c: strb at + 0xc4
    Ctx c{};
    c.x[19] = map();                  // 0x1076440
    g_hook(&c, base() + 0x1076448, nullptr);
    assert(c.x[19] == map());
    const bool open = wanted() && !g_room;   // + 0xc4, and the player's 0x240 answers 0
    switch (map_state()) {
        case 0: if (open) map_state() = 1, ++g_pictures, g_opened_at = g_y; break;   // 0x1076704
        case 1: map_state() = 2; break;                                              // 0x1076754
        case 2: map_state() = 3; break;                                              // 0x1076794
        case 3: if (!open) map_state() = 4; break;                                   // 0x10767d4
        case 4: map_state() = 5; break;                                              // 0x107682c
        case 5: map_state() = 0; break;
    }
}
void frames(int n = 10) { while (n--) frame(); }
void menu(bool open) { g_menu = open, g_hud = !open; }   // the pause menu hides the HUD
bool shown() { return map_state() == 3; }

bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
void log_line(const char*, ...) {}
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_inline(uint64_t a, InlineHookFn fn, void*) { assert(a == base() + 0x1076448 && !g_hook); g_hook = fn; return 1; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::Minimap || k == Key::Testing); return k == Key::Testing ? g_testing : g_on; }
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    ++g_calls;
    const uint64_t f = fn - base();
    if (f == L::kIsOnline) c->x[0] = g_online;
    else if (f == L::kHudAllows) c->x[0] = g_hud;
    else if (f == L::kWidgetPlayer) { assert(c->x[0] == map() + 0x30); c->x[0] = 0xab00 | g_player; }   // a byte: the rest is not ours
    else if (f == 0xec380) c->x[0] = g_height;
    else if (f == 0xb53ba0) {   // 0xfc7ccc .. 0xfc7ce0: x in the low half of x0, y in the high half, z in x1
        assert(c->x[0] == map() && c->x[1] == 1);
        const float xy[] = {-600, g_y}, z = 7;
        std::memcpy(&c->x[0], xy, 8);
        std::memcpy(&c->x[1], &z, 4);
    } else {
        assert(f == 0xb5d1c0 && c->x[0] == map() + 0x30 && c->x[1] == 1 && c->x[3] == 1 && c->x[4] == 0);
        float to[3];
        std::memcpy(to, reinterpret_cast<void*>(c->x[2]), sizeof to);   // 0xb5d1f0, 0xb5d1f8
        assert(to[0] == -600 && to[2] == 7);
        g_y = to[1], ++g_moves;
    }
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    pkp::HookSet hooks;
    pkp::kMinimapFeature.install({base(), hooks});
    assert(hooks.size() == 1 && !pkp::kMinimapFeature.in_vanilla);
    g_y = -240;

    frames();   // off: nothing in the world, the pause menu's map as ever, and no call into the game
    assert(map_state() == 0);
    menu(true), frames();
    assert(shown() && g_opened_at == -240);
    menu(false), frames();
    assert(map_state() == 0 && g_calls == 0);

    g_on = true;
    frames();   // no town yet
    at<uint64_t>(base() + L::kGameState) = state();
    at<uint32_t>(state() + L::kTripRecord) = 1;
    frames();
    assert(map_state() == 0);
    at<uint32_t>(state() + L::kTripRecord) = L::kStageRecordReady;
    g_testing = false, frames();
    assert(map_state() == 0);
    g_testing = true, g_online = true, frames();
    assert(map_state() == 0);
    g_online = false, g_player = 1, frames();
    assert(map_state() == 0 && g_moves == 0);
    g_player = 0;

    g_pictures = 0;
    frames(1000);   // on: opens once, raised once
    assert(shown() && g_y == -30 && g_moves == 1 && g_pictures == 1);

    menu(true), frames();   // the pause menu: ours closes, the game's opens in its own place
    assert(shown() && g_opened_at == -240 && g_y == -240 && g_pictures == 2);
    frames(100);
    assert(g_moves == 2);
    menu(false), frames(20);
    assert(shown() && g_opened_at == -30 && g_y == -30);

    g_hud = false, frames();   // a talk, or Hide Screen Info
    assert(map_state() == 0 && g_y == -240);
    g_hud = true, frames();
    assert(shown() && g_y == -30);

    g_room = true, frames();   // indoors, as in the pause menu
    assert(map_state() == 0);
    g_room = false, frames();
    assert(shown() && g_y == -30);

    g_y = -240, map_state() = 0;   // another town: a new HUD, at the map's own place
    frames();
    assert(shown() && g_y == -30);
    g_y = -240, map_state() = 0, g_hud = false;   // the same, with the HUD away: not lowered below its own place
    frames();
    assert(g_y == -240);
    g_hud = true, g_height = 720, frames();
    assert(shown() && std::fabs(g_y + 100) < 0.01f);
    g_height = 1080;   // docked: back to where it came from

    g_on = false, frames();   // turned off
    assert(map_state() == 0 && g_y == -240);
    g_calls = 0, frames();
    assert(g_calls == 0);
}
