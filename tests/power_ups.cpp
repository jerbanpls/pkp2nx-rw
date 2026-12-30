// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Longer Food Power-Ups inside stand-ins that do what main 3.0.0 does with a meal's uses (addresses are main 3.0.0).
#include <cassert>
#include <map>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_power_ups.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;

namespace {
constexpr uint64_t kBase = 0x10000000;
std::map<uint64_t, nxrt::SiteHookFn> g_hooks;
bool g_testing, g_online;
int g_times, g_logs;

void log_line(const char*, ...) { g_logs++; }
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; return h; }();

// The save's fields of one move: u32 uses left, u16 most uses, u8 on, u8 stronger.
struct Move { uint32_t left; uint16_t most; bool on, strong; } g_move;

// 0x60e3a0..0x60e3b4, then 0x329720.
void eat(uint32_t uses, bool strong) {
    Ctx c{};
    c.x[0] = 0x1234, c.x[1] = 10, c.x[2] = uses, c.x[3] = strong;
    assert(g_hooks.at(kBase + 0x60e3b4)(&c, 0, nullptr) == 0);   // the game's call is made
    assert(c.x[0] == 0x1234 && c.x[1] == 10 && c.x[3] == strong);
    const uint32_t w2 = static_cast<uint32_t>(c.x[2]);
    if (g_move.most < w2) g_move.most = static_cast<uint16_t>(w2), g_move.left = w2;                  // 0x32978c, strh 0x3297a0, str 0x3297d4
    else g_move.left = g_move.left + w2 < g_move.most ? g_move.left + w2 : g_move.most;               // 0x32981c..0x329830
    g_move.on = true, g_move.strong |= strong;                                                       // 0x3298ac, 0x329870
}
// 0x323d28 with w2 = 1.
void use() {
    if (static_cast<int32_t>(g_move.left) < 1) return;   // 0x323db4
    if (--g_move.left == 0) g_move = {};                 // 0x323dc8..0x323e4c
}
int uses_until_off() {
    int n = 0;
    for (; g_move.on; ++n) use();
    return n;
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_call(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::Testing); return g_testing; }
int settings::get_int(Key k) { assert(k == Key::LongPowerUps); return g_times; }
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    assert(fn == kBase + pkp::layout::kIsOnline);
    c->x[0] = g_online;
}

int main() {
    pkp::HookSet hooks;
    pkp::kPowerUpsFeature.install({kBase, hooks});
    assert(hooks.size() == 1 && !pkp::kPowerUpsFeature.in_vanilla);

    // Off, Testing off, or in Link Play: the game's own uses.
    for (int i = 0; i < 3; i++) {
        g_times = i == 0 ? 1 : 5, g_testing = i != 1, g_online = i == 2;
        eat(20, true);
        assert(g_move.strong && uses_until_off() == 20 && g_logs == 0);
    }

    g_testing = true, g_online = false;
    for (int times : {2, 3, 5}) {
        g_times = times;
        eat(20, false);
        assert(!g_move.strong && uses_until_off() == 20 * times);
    }
    assert(g_logs == 3);

    // Over a power-up from before the row was on: the larger one.
    g_times = 1;
    eat(20, false);
    use();
    g_times = 5;
    eat(20, false);
    assert(g_move.left == 100 && g_move.most == 100);
    // The row off with uses left: a meal adds its own amount, all of it runs out, and the next meal is the game's own again.
    for (int i = 0; i < 50; i++) use();
    g_times = 1;
    eat(20, false);
    assert(g_move.left == 70 && uses_until_off() == 70 && g_move.most == 0);
    eat(20, false);
    assert(uses_until_off() == 20);

    // The most uses are saved as a u16; no uses stays no uses.
    g_times = 5;
    eat(20000, false);
    assert(g_move.left == 0xffff && g_move.most == 0xffff);
    g_move = {}, g_logs = 0;
    eat(0, false);
    assert(g_move.left == 0 && g_logs == 0);
}
