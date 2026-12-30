// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs Hide Screen Info on a made-up game memory. hide() and show() do what the game's 0x108c3b8 and 0x108ba50 do to the list of
// reasons and to the HUD, and nothing else.
#include <sys/mman.h>

#include <cassert>
#include <cstring>

#include "core/pkp_feature.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;
namespace nxrt::games::pkp { extern const Feature kHideInfoFeature; }

namespace {
uint8_t* g_mem;
constexpr uint64_t kSize = 0x6000000;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t owner() { return base() + 0x4000000; }
uint64_t state() { return base() + 0x5000000; }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }
uint32_t& reasons() { return at<uint32_t>(owner() + 0x1294); }

bool g_on, g_testing = true, g_online, g_hud = true;
uint64_t g_buttons;
int g_calls;

void hide(uint32_t bit) {   // 0x108c410 .. 0x108c468
    const uint32_t was = reasons();
    reasons() = was | 1u << bit;
    if (!(was & 0x1fbffff) && reasons() & 0x1fbffff) g_hud = false;
}
void show(uint32_t bit) {   // 0x108baf4 .. 0x108bc10, with no delay
    const uint32_t was = reasons();
    reasons() = was & ~(1u << bit);
    if (was & 0x1fbffff && !(reasons() & 0x1fbffff)) g_hud = true;
}

bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
void log_line(const char*, ...) {}
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();
void frames(int n) { for (Ctx c{}; n; --n) pkp::kHideInfoFeature.game_frame(&c); }
void hold(int n = 30) { g_buttons = 0; frames(1); g_buttons = 1 << 4; frames(n); g_buttons = 0; }
}  // namespace

namespace nxrt { const O2nModHost* g_host = &g_test_host; }
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::HideInfo || k == Key::Testing); return k == Key::Testing ? g_testing : g_on; }
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp
extern "C" uint64_t pkp_pad_buttons(void) { return g_buttons; }
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    const uint64_t f = fn - base();
    if (f == L::kIsOnline) { c->x[0] = g_online; return; }
    assert((f == 0x108c3b8 || f == 0x108ba50) && c->x[0] == owner() && c->x[1] == 0 && c->x[2] == 20 && c->x[3] == 0);
    g_calls++;
    if (f == 0x108c3b8) hide(20); else show(20);
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    pkp::HookSet hooks;
    pkp::kHideInfoFeature.install({base(), hooks});
    hold();   // before the game has its screens
    at<uint64_t>(base() + 0x36e3ca8) = owner();   // 0xb9cca0 loads the owner from here
    hold();   // no game state
    at<uint64_t>(base() + L::kGameState) = state();
    at<uint32_t>(state() + L::kTripRecord) = L::kStageRecordReady;
    hold();   // off
    assert(g_calls == 0 && hooks.size() == 0);

    g_on = true, g_testing = false;
    hold();   // Testing off
    assert(g_calls == 0);
    g_testing = true;   // a held stick acts once, a short press never
    hold(29);
    assert(g_hud && g_calls == 0);
    hold(300);
    assert(!g_hud && g_calls == 1);
    frames(1000);
    assert(!g_hud && g_calls == 1);
    hold();
    assert(g_hud && !reasons() && g_calls == 2);

    hold();   // a menu or talk opens: ours ends at once, and the HUD is back when the game's own reasons are gone
    hide(16), hide(19);
    frames(1);
    assert(!g_hud && reasons() == (1u << 16 | 1u << 19));
    hold();   // nothing while it is open
    assert(reasons() == (1u << 16 | 1u << 19));
    show(16), show(19);
    assert(g_hud);

    hide(18);   // the one reason that hides nothing
    hold();
    assert(!g_hud);
    frames(5);
    assert(!g_hud);
    show(18);

    at<uint32_t>(state() + L::kTripRecord) = 1;   // another town, or the same one again
    frames(1);
    assert(g_hud && !reasons());
    hold();
    assert(g_hud);
    at<uint32_t>(state() + L::kTripRecord) = L::kStageRecordReady;

    hold();   // Link Play opens
    assert(!g_hud);
    g_online = true;
    frames(1);
    assert(g_hud);
    hold();
    assert(g_hud);
    g_online = false;

    hold();   // turned off
    assert(!g_hud);
    g_on = false;
    frames(1);
    assert(g_hud && !reasons());
}
